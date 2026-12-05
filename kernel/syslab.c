#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "spinlock.h"
#include "proc.h"

// Only expose the caller's own counters. No user pointers or kernel addresses.
uint64
sys_schedstat(void)
{
  int which;
  argint(0, &which);
  struct proc *p = myproc();
  if (which == 0)
    return p->cpu_ticks;
  if (which == 1)
    return p->timer_preemptions;
  return -1;
}
