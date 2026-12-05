// Independent build switches for the four extra credit experiments.
// The Makefile enables the experiments; LABFLAGS='' selects the baseline.
#ifndef XV6_LAB_H
#define XV6_LAB_H
#ifndef LAB_QUANTUM
#define LAB_QUANTUM 1
#endif
#ifndef LAB_LAZY_HEAP
#define LAB_LAZY_HEAP 0
#endif
#ifndef LAB_PIPE_SIZE
#define LAB_PIPE_SIZE 512
#endif
#ifndef LAB_APPEND
#define LAB_APPEND 0
#endif
#if LAB_QUANTUM < 1
#error "LAB_QUANTUM must be positive"
#endif
#if LAB_LAZY_HEAP != 0 && LAB_LAZY_HEAP != 1
#error "LAB_LAZY_HEAP must be 0 or 1"
#endif
#if LAB_APPEND != 0 && LAB_APPEND != 1
#error "LAB_APPEND must be 0 or 1"
#endif
#endif
