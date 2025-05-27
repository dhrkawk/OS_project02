#include "kernel/types.h"
#include "user/user.h"
#include "thread.h"
#include "kernel/param.h"
#include "kernel/riscv.h"

int
thread_create(void (*start_routine)(void*, void*), void *arg1, void *arg2)
{
    void *raw = malloc(2 * PGSIZE);
    if (raw == 0){
        return -1;
    }

    void *stack = (void *)(((uint64)raw + PGSIZE - 1) & ~(PGSIZE - 1));

    int tid = clone((uint64)start_routine, (uint64)arg1, (uint64)arg2, (uint64)stack);

    if (tid < 0) {
        free(raw); // 실패 시 스택 해제
        return -1;
    }
    return tid;
}

int
thread_join()
{
    void *stack;
    printf("check enter thread_join\n");
    int pid = join((void **)&stack);
    if (pid < 0)
        return -1;

    free(stack);  // 스택은 thread_create에서 malloc한 것
    return pid;
}
