// appenddemo: checks how independent opens of one file share writes.
//
//   appenddemo baseline   O_APPEND requests on the original kernel:
//                         the flag is ignored and writers overwrite.
//   appenddemo append     O_APPEND opens: every write lands at the current
//                         end of the file, even with several processes.
//   appenddemo plain      ordinary opens must still overwrite on either build.
//
// Prints "PASS <mode>" and exits 0, or prints FAIL lines and exits 1.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "user/user.h"

#define FILE    "appendfile"
#define NCHILD  4   // concurrent writer processes
#define NREC    40  // records written by each child
#define RECSZ   32  // one record = one write() call, far below one log chunk

int failures = 0;

void
check(int ok, char *what)
{
  if (!ok) {
    printf("FAIL %s\n", what);
    failures++;
  }
}

// Read the whole test file into buf; returns the number of bytes read.
int
readall(char *buf, int max)
{
  int fd = open(FILE, O_RDONLY);
  int total = 0;
  int n;

  if (fd < 0)
    return -1;
  while (total < max && (n = read(fd, buf + total, max - total)) > 0)
    total += n;
  close(fd);
  return total;
}

int
filesize(void)
{
  struct stat st;
  int fd = open(FILE, O_RDONLY);

  if (fd < 0 || fstat(fd, &st) < 0)
    return -1;
  close(fd);
  return (int)st.size;
}

// Two descriptors from two separate open() calls write in turn.
// "mode" is 0 for ordinary opens or O_APPEND.
void
two_writers(int mode, char *expect)
{
  char buf[32];
  int a, b, n;

  unlink(FILE);
  a = open(FILE, O_CREATE | O_WRONLY | mode);
  b = open(FILE, O_WRONLY | mode);
  check(a >= 0 && b >= 0, "open two descriptors");
  check(write(a, "aaaa", 4) == 4, "write aaaa");
  check(write(b, "bbbb", 4) == 4, "write bbbb");
  check(write(a, "cccc", 4) == 4, "write cccc");
  close(a);
  close(b);

  n = readall(buf, sizeof(buf) - 1);
  buf[n < 0 ? 0 : n] = 0;
  printf("two independent writers produced \"%s\" (%d bytes)\n", buf, n);
  check(n == strlen(expect) && strcmp(buf, expect) == 0,
        "two writers content");
  check(filesize() == strlen(expect), "two writers file size");
}

// Without O_APPEND, a descriptor still writes at its own offset.
// With O_APPEND, reads use the offset but writes go to the end.
void
offsets(void)
{
  char buf[32];
  int fd, n;

  // File currently holds "aaaabbbbcccc".
  fd = open(FILE, O_RDWR);
  check(write(fd, "XX", 2) == 2, "plain write");
  close(fd);
  n = readall(buf, sizeof(buf) - 1);
  buf[n < 0 ? 0 : n] = 0;
  check(strcmp(buf, "XXaabbbbcccc") == 0, "plain open overwrites at offset 0");

  fd = open(FILE, O_RDWR | O_APPEND);
  check(read(fd, buf, 2) == 2 && buf[0] == 'X' && buf[1] == 'X',
        "append descriptor reads from offset 0");
  check(write(fd, "dd", 2) == 2, "append write after read");
  close(fd);
  n = readall(buf, sizeof(buf) - 1);
  buf[n < 0 ? 0 : n] = 0;
  printf("after plain + append writes: \"%s\"\n", buf);
  check(strcmp(buf, "XXaabbbbccccdd") == 0, "append write goes to end");
  check(filesize() == 14, "size after offset checks");
}

// Several processes each open the file on their own and append records.
void
concurrent(int append)
{
  static char data[NCHILD * NREC * RECSZ + RECSZ];
  int count[NCHILD], last[NCHILD];
  int i, j, n, status, ok;
  char rec[RECSZ];

  unlink(FILE);
  close(open(FILE, O_CREATE | O_WRONLY));

  for (i = 0; i < NCHILD; i++) {
    int pid = fork();
    if (pid < 0) {
      check(0, "fork");
      return;
    }
    if (pid == 0) {
      int fd = open(FILE, O_WRONLY | O_APPEND);
      if (fd < 0)
        exit(2);
      for (j = 0; j < NREC; j++) {
        memset(rec, 'A' + i, RECSZ);
        rec[1] = '0' + j / 100;
        rec[2] = '0' + (j / 10) % 10;
        rec[3] = '0' + j % 10;
        rec[RECSZ - 1] = '\n';
        if (write(fd, rec, RECSZ) != RECSZ)
          exit(3);
      }
      close(fd);
      exit(0);
    }
  }
  for (i = 0; i < NCHILD; i++) {
    wait(&status);
    check(status == 0, "child exit status");
  }

  n = readall(data, sizeof(data));
  printf("%d writers x %d records x %d bytes -> file has %d bytes\n",
         NCHILD, NREC, RECSZ, filesize());
  int expected = (append ? NCHILD : 1) * NREC * RECSZ;
  check(n == expected, "concurrent file size");
  check(filesize() == expected, "concurrent fstat size");

  for (i = 0; i < NCHILD; i++) {
    count[i] = 0;
    last[i] = -1;
  }
  ok = 1;
  for (i = 0; i + RECSZ <= n; i += RECSZ) {
    char *r = data + i;
    int who = r[0] - 'A';
    int seq = (r[1] - '0') * 100 + (r[2] - '0') * 10 + (r[3] - '0');
    if (who < 0 || who >= NCHILD || r[RECSZ - 1] != '\n') {
      ok = 0;
      continue;
    }
    // A record is intact only if no other writer's bytes are inside it.
    for (j = 4; j < RECSZ - 1; j++)
      if (r[j] != r[0])
        ok = 0;
    if ((append && seq != last[who] + 1) ||
        (!append && seq != i / RECSZ))
      ok = 0;
    last[who] = seq;
    count[who]++;
  }
  check(ok, "records intact and in order per writer");
  if (append)
    for (i = 0; i < NCHILD; i++)
      check(count[i] == NREC, "records counted per writer");
}

// O_APPEND has no meaning for a device such as the console.
void
device(void)
{
  int fd = open("console", O_WRONLY | O_APPEND);
  check(fd < 0, "O_APPEND rejected on console device");
  if (fd >= 0)
    close(fd);
}

int
main(int argc, char *argv[])
{
  if (argc == 2 && strcmp(argv[1], "baseline") == 0) {
    // Pass the SAME flag and run the SAME writers as the modified test.
    two_writers(O_APPEND, "bbbbcccc");
    concurrent(0);
    if (failures == 0)
      printf("PASS baseline\n");
  } else if (argc == 2 && strcmp(argv[1], "append") == 0) {
    two_writers(O_APPEND, "aaaabbbbcccc");
    offsets();
    concurrent(1);
    device();
    if (failures == 0)
      printf("PASS append\n");
  } else if (argc == 2 && strcmp(argv[1], "plain") == 0) {
    two_writers(0, "bbbbcccc");
    if (failures == 0)
      printf("PASS plain\n");
  } else {
    printf("usage: appenddemo baseline|append|plain\n");
    exit(1);
  }
  unlink(FILE);
  exit(failures == 0 ? 0 : 1);
}
