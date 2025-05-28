#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

int thread_create(void (*fn)(void*, void*), void *arg1, void *arg2);
int thread_join(void);

void
thread_func(void *arg1, void *arg2)
{
  printf("Thread: calling exec...\n");

  char *argv[] = { "echo", "hello", "from", "thread", 0 };

  // thread에서 exec 호출
  if (exec("echo", argv) < 0) {
    printf("Thread: exec failed\n");
    exit(1);
  }

  // 절대 도달하지 않음
  printf("Thread: after exec (should not see this)\n");
}

int
main(int argc, char *argv[])
{
  int tid;

  printf("Main: creating thread...\n");
  tid = thread_create(thread_func, 0, 0);
  if (tid < 0) {
    printf("Main: failed to create thread\n");
    exit(1);
  }

  thread_join();  // 사실 exec 성공하면 도달하지 않음
  printf("Main: joined thread (should not reach here if exec worked)\n");

  exit(0);
}