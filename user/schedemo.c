#include "kernel/types.h"
#include "user/user.h"

// Two CPU-bound children each consume twelve of their own timer ticks.
int
main(int argc, char **argv)
{
  int quantum = argc == 2 ? atoi(argv[1]) : 0;
  int gate[2], status;
  if (quantum < 1 || pipe(gate) < 0 || schedstat(2) != -1) {
    printf("FAIL scheduling: use schedemo 1 or schedemo 4\n");
    exit(1);
  }
  for (int worker = 0; worker < 2; worker++) {
    int pid = fork();
    if (pid < 0) {
      printf("FAIL scheduling: fork\n");
      exit(1);
    }
    if (pid == 0) {
      char token;
      close(gate[1]);
      if (read(gate[0], &token, 1) != 1)
        exit(1);
      close(gate[0]);
      int before_ticks = schedstat(0);
      int before_yields = schedstat(1);
      while (schedstat(0) - before_ticks < 12)
        ;
      int ticks = schedstat(0) - before_ticks;
      int preemptions = schedstat(1) - before_yields;
      printf("worker=%d cpu_ticks=%d timer_preemptions=%d expected_quantum=%d\n",
             worker, ticks, preemptions, quantum);
      // Allow one boundary tick: the first slice can already be partly used.
      if (preemptions < (ticks - 1) / quantum ||
          preemptions > (ticks + quantum) / quantum) {
        printf("FAIL scheduling: preemption count does not match quantum\n");
        exit(1);
      }
      exit(0);
    }
  }
  close(gate[0]);
  if (write(gate[1], "go", 2) != 2)
    exit(1);
  close(gate[1]);
  for (int i = 0; i < 2; i++) {
    if (wait(&status) < 0 || status != 0) {
      printf("FAIL scheduling: worker failed\n");
      exit(1);
    }
  }
  printf("PASS scheduling\n");
  exit(0);
}
