// memdemo: check how ordinary sbrk() grows the heap.
//
//   memdemo eager   expect the original xv6 behavior: sbrk() allocates
//                   every page immediately, so a 160 MiB request fails
//                   on a 128 MiB machine.
//   memdemo lazy    expect LAB_LAZY_HEAP=1: sbrk() only reserves address
//                   space, and pages are allocated when first touched.
//
// Both modes then check the same heap rules on the grown region: new
// memory reads as zero, shrinking removes pages, fork copies memory
// privately, the kernel can copy into and out of untouched heap pages,
// and touching memory past the end of the heap kills the process.
// Prints "PASS memory" and exits 0, or prints FAIL and exits 1.

#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

#define PGSIZE 4096
#define BIG (160 * 1024 * 1024)  // more than QEMU's 128 MiB of RAM
#define SMALL (64 * PGSIZE)      // region used by eager mode
#define TAIL (16 * PGSIZE)       // amount removed by the shrink test

static void
fail(char *why)
{
  printf("FAIL memory: %s\n", why);
  exit(1);
}

// Write to addr in a child; return 1 if the kernel killed the child.
static int
child_killed(char *addr)
{
  int pid = fork();
  if (pid < 0)
    fail("fork");
  if (pid == 0) {
    *(volatile char *)addr = 1;
    exit(0);  // only reached if the write was allowed
  }
  int status = 0;
  wait(&status);
  return status == -1;
}

// Returns 1 if all n bytes at p are zero.
static int
all_zero(char *p, int n)
{
  for (int i = 0; i < n; i++)
    if (p[i] != 0)
      return 0;
  return 1;
}

int
main(int argc, char *argv[])
{
  int lazy;
  if (argc == 2 && strcmp(argv[1], "lazy") == 0)
    lazy = 1;
  else if (argc == 2 && strcmp(argv[1], "eager") == 0)
    lazy = 0;
  else {
    printf("usage: memdemo eager|lazy\n");
    exit(1);
  }

  // 1. The differential test: ask ordinary sbrk() for more than RAM.
  char *start = sbrk(0);
  char *big = sbrk(BIG);
  char *base;
  int size;
  if (lazy) {
    if (big == SBRK_ERROR)
      fail("sbrk(160 MiB) was rejected; heap growth is eager");
    if (sbrk(0) != start + BIG)
      fail("heap size did not grow by 160 MiB");
    base = big;
    size = BIG;
  } else {
    if (big != SBRK_ERROR)
      fail("sbrk(160 MiB) succeeded; heap growth is not eager");
    if (sbrk(0) != start)
      fail("failed sbrk changed the heap size");
    base = sbrk(SMALL);
    if (base == SBRK_ERROR)
      fail("sbrk of a small region failed");
    size = SMALL;
  }
  printf("memdemo: %s heap of %d KiB at %p\n", lazy ? "lazy" : "eager",
         size / 1024, base);

  // 2. Touch a few far-apart pages: each must start zeroed.
  char *pages[3] = { base, base + size / 2, base + size - PGSIZE };
  for (int i = 0; i < 3; i++) {
    if (!all_zero(pages[i], PGSIZE))
      fail("new heap page is not zero");
    pages[i][0] = 'a' + i;
    pages[i][PGSIZE - 1] = 'A' + i;
  }
  for (int i = 0; i < 3; i++)
    if (pages[i][0] != 'a' + i || pages[i][PGSIZE - 1] != 'A' + i)
      fail("heap page lost its data");

  // 3. Fork isolation: the child sees the parent's data, and its own
  //    writes (to touched and untouched pages) do not reach the parent.
  char *untouched = base + size / 4;
  int pid = fork();
  if (pid < 0)
    fail("fork");
  if (pid == 0) {
    if (pages[1][0] != 'b' || !all_zero(untouched, PGSIZE))
      exit(2);
    pages[1][0] = 'X';
    untouched[0] = 'Y';
    exit(0);
  }
  int status = -1;
  wait(&status);
  if (status != 0)
    fail("child did not see the parent's heap");
  if (pages[1][0] != 'b' || untouched[0] != 0)
    fail("child's writes changed the parent's heap");

  // 4. Kernel copies: read() copies out to an untouched page, and
  //    write() copies in from another untouched page.
  int fds[2];
  char msg[] = "hello heap";
  char back[sizeof(msg)];
  char *dst = base + size / 4 + 8 * PGSIZE;
  char *src = base + (size / 4) * 3;
  if (pipe(fds) < 0)
    fail("pipe");
  if (write(fds[1], msg, sizeof(msg)) != sizeof(msg) ||
      read(fds[0], dst, sizeof(msg)) != sizeof(msg) ||
      strcmp(dst, msg) != 0)
    fail("read() into an untouched heap page");
  memset(back, 'z', sizeof(back));
  if (write(fds[1], src, sizeof(back)) != sizeof(back) ||
      read(fds[0], back, sizeof(back)) != sizeof(back) ||
      !all_zero(back, sizeof(back)))
    fail("write() from an untouched heap page");
  close(fds[0]);
  close(fds[1]);

  // 5. Out of range: touching past the end of the heap kills the process.
  char *end = sbrk(0);
  if (!child_killed(end + 16 * PGSIZE))
    fail("touching past the heap end was not killed");

  // 6. Shrink: removed pages become invalid, and growing again gives
  //    fresh zero pages instead of the old data.
  char *last = pages[2];
  if (sbrk(-TAIL) == SBRK_ERROR || sbrk(0) != end - TAIL)
    fail("shrinking the heap");
  if (!child_killed(last))
    fail("touching a removed heap page was not killed");
  if (sbrk(TAIL) != end - TAIL)
    fail("growing the heap again");
  if (!all_zero(last, PGSIZE))
    fail("regrown heap page kept old data");

  // 7. Give everything back, including pages that were never touched.
  if (sbrk(-(sbrk(0) - start)) == SBRK_ERROR || sbrk(0) != start)
    fail("returning the heap");

  printf("PASS memory %s\n", lazy ? "lazy" : "eager");
  exit(0);
}
