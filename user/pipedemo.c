#include "kernel/types.h"
#include "user/user.h"

static char buffer[1024];

static void
fail(char *message)
{
  printf("FAIL pipe: %s\n", message);
  exit(1);
}

int
main(int argc, char **argv)
{
  int larger = argc == 2 && strcmp(argv[1], "large") == 0;
  int data[2], report[2], status;
  if (argc != 2 || (!larger && strcmp(argv[1], "small") != 0))
    fail("use pipedemo small or pipedemo large");
  if (pipe(data) < 0 || pipe(report) < 0)
    fail("pipe allocation");
  for (int i = 0; i < sizeof(buffer); i++)
    buffer[i] = i % 127;
  int pid = fork();
  if (pid < 0)
    fail("fork");
  if (pid == 0) {
    close(data[0]);
    close(report[0]);
    int start = uptime();
    int result[2];
    result[0] = write(data[1], buffer, sizeof(buffer));
    result[1] = uptime() - start;
    if (write(report[1], result, sizeof(result)) != sizeof(result))
      exit(1);
    close(data[1]);
    close(report[1]);
    exit(0);
  }
  close(data[1]);
  close(report[1]);
  // The consumer deliberately waits. A 512-byte pipe cannot hold 1024 bytes.
  pause(5);
  int total = 0, n;
  while ((n = read(data[0], buffer, sizeof(buffer))) > 0) {
    for (int i = 0; i < n; i++)
      if (buffer[i] != (total + i) % 127)
        fail("data mismatch");
    total += n;
  }
  int result[2];
  if (read(report[0], result, sizeof(result)) != sizeof(result))
    fail("missing writer report");
  close(data[0]);
  close(report[0]);
  if (wait(&status) < 0 || status || total != 1024 || result[0] != 1024)
    fail("incomplete transfer");
  printf("write_bytes=%d writer_elapsed_ticks=%d consumer_delay_ticks=5\n",
         result[0], result[1]);
  if ((larger && result[1] > 1) || (!larger && result[1] < 4))
    fail("blocking behavior does not match expected capacity");

  // Force many wraparounds and verify all bytes, then EOF.
  if (pipe(data) < 0)
    fail("stream pipe");
  pid = fork();
  if (pid < 0)
    fail("stream fork");
  if (pid == 0) {
    close(data[0]);
    for (int i = 0; i < 128; i++) {
      memset(buffer, i % 127, 97);
      if (write(data[1], buffer, 97) != 97)
        exit(1);
    }
    close(data[1]);
    exit(0);
  }
  close(data[1]);
  if (read(data[0], buffer, 0) != 0)
    fail("zero-length read");
  total = 0;
  while ((n = read(data[0], buffer, sizeof(buffer))) > 0) {
    for (int i = 0; i < n; i++)
      if (buffer[i] != ((total + i) / 97) % 127)
        fail("wraparound data mismatch");
    total += n;
  }
  close(data[0]);
  if (n < 0 || wait(&status) < 0 || status || total != 128 * 97)
    fail("stream length or EOF");
  if (pipe(data) < 0)
    fail("broken-reader pipe");
  close(data[0]);
  if (write(data[1], "x", 1) != -1)
    fail("closed reader should reject write");
  close(data[1]);
  printf("wraparound_bytes=%d zero_read=0 broken_reader=-1\n", total);
  printf("PASS pipe\n");
  exit(0);
}
