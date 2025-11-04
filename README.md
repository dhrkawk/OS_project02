# OS Project 02 — xv6 Kernel Threads (clone/join)

xv6 운영체제에 커널 스레드 기능을 추가하고, 프로세스/스레드 생명주기와 메모리, exec/exit/kill 동작을 스레드 친화적으로 재설계한 프로젝트입니다.

---

## 구현 요약

| 기능 | 설명 |
|------|------|
| **커널 스레드 생성** | `clone()`, `join()` 시스템 콜 및 `allocthread()` 구현 |
| **유저 스레드 라이브러리** | `thread_create()`, `thread_join()`에서 스택 할당/해제 및 정렬 처리 |
| **trapframe 분리** | 각 스레드마다 개별 `trapframe` 페이지와 `trapframe_va` 매핑 |
| **공유 주소 공간 관리** | `pagetable` 공유 + `shared_sz` 포인터와 별도 락으로 `sbrk/growproc` 동기화 |
| **종료/kill/exec 재정의** | `thread_exit()`, `kill_threads()`, exec 시 멀티스레드 안전하게 정리 |
| **테스트 코드** | thread_basic/inc/fork/sbrk/kill/exec 등 총 6개 테스트 통과로 검증 |

---

## 설계 사고 포인트

### 1. 스레드와 프로세스의 pagetable 공유를 전제로 한 free 전략

- 스레드는 부모 프로세스와 **동일한 pagetable을 공유**하므로, 스레드 쪽에서 `proc_freepagetable()`를 호출하면 안 됨.
- 대신 `freeproc()`에서  
  - 스레드인 경우: 자신의 `trapframe_va` 매핑만 `uvmunmap()`으로 해제하고,  
  - 프로세스인 경우에만 `proc_freepagetable()`로 pagetable 전체를 해제하도록 분기.  
- 이렇게 해서 “스레드 하나 죽었다고 전체 주소 공간이 날아가는” 상황을 막고, 프로세스 종료 시점에만 페이지 테이블을 정리하도록 설계.

### 2. shared_sz + 별도 락으로 sbrk 동시성 제어

- 스레드들은 같은 `pagetable`을 공유하므로, 유저 입장에서는 하나의 프로세스처럼 `sbrk()`로 힙을 같이 키워야 함.
- 이를 위해 `sz`를 직접 쓰지 않고, 모든 스레드가 같은 `shared_sz` 포인터를 통해 크기를 공유하도록 설계.
- `shared_sz`는 여러 스레드/프로세스에서 동시에 접근할 수 있으므로, **별도의 `shared_sz_lock`으로 보호**해 `growproc()`과 `sys_sbrk()`에서 경쟁 조건을 제거.

### 3. exit / thread_exit / kill / kill_threads 설계

- 자식 스레드들은 부모 프로세스와 **동일한 pagetable을 공유**하므로,
  프로세스가 스레드를 정리하지 않고 바로 `exit()` 하면 아직 살아 있는 스레드가 같은 pagetable을 참조하다가 panic에 빠질 수 있음.
- 그래서 다음과 같이 역할을 분리:
  - 스레드가 `exit()`를 호출하면 → `thread_exit()`로 분기해서 스레드만 ZOMBIE로 만든 뒤, 주소 공간은 유지.
  - 프로세스가 `exit()`를 호출하면 → 먼저 `kill_threads()`로 같은 pagetable을 공유하는 스레드들을 전부 killed 상태로 만들고,  
    모든 스레드가 ZOMBIE/UNUSED가 될 때까지 확인한 다음에야 자신을 정리.
- `kill()`도 마찬가지로, pid 하나만 죽이는 것이 아니라 `kill_threads()`를 통해 **동일 프로세스의 모든 스레드를 함께 종료**하도록 구현.

### 4. exec + 멀티스레드 조합에서의 crash 방지

- 처음에는 “스레드가 `exec()`를 호출하면 그 스레드를 `p->is_thread = 0`으로 바꿔서 새 프로세스로 취급”하는 아이디어를 떠올림.
- 하지만 멀티스레드 상황에서는 **아직 살아 있는 main process가 같은 pagetable을 쓰고 있는데, exec 쪽에서 그 pagetable을 free** 해버릴 수 있어서 panic 위험이 있음.
- 따라서 최종 설계는 다음과 같이 정리:
  - `exec()` 호출 시, 먼저 `kill_threads(p)`로 같은 주소 공간의 다른 스레드를 모두 죽이고,
  - 모든 스레드가 ZOMBIE/UNUSED가 될 때까지 기다린 뒤,
  - 새 `pagetable`을 만들어 현재 프로세스를 새 프로그램으로 교체.
- 스레드가 `exec()`를 호출한 경우에는, 그 스레드의 `trapframe_va` 매핑을 먼저 unmap 해서 **기존 스레드용 trapframe 영역이 깨끗하게 정리**되도록 처리.

### 5. trapframe_va 매핑과 페이지 정렬 스택 (Troubleshooting에서 설계로 승화)

- 초기에 `np->trapframe_va = TRAPFRAME - ((np - proc + 1) * PGSIZE)` 같이 `proc[]` 인덱스를 기반으로 trapframe을 배치하려 했지만,  
  동적으로 스레드를 생성/해제하면서 중간 인덱스가 재사용되면 **trapframe 주소가 충돌할 수 있다는 문제**를 발견.
- 이를 해결하기 위해 `tid`를 도입하고,  
  `trapframe_va = TRAPFRAME - (tid + 1) * PGSIZE` 형태로 “스레드 논리 ID” 기준으로 매핑하도록 변경.  
  → 스레드 배열 재사용과 무관하게 안정적인 trapframe 영역 확보.
- 한편, `sys_clone()`에서 스택은 **페이지 정렬 + 최소 1페이지 크기**라는 명세를 만족해야 하는데, 단순 `malloc(PGSIZE)`는 정렬을 보장하지 않음.
- 그래서 `thread_create()`에서
  - `raw = malloc(2 * PGSIZE)`로 넉넉히 할당 후,
  - 상위 비트를 마스킹해 페이지 경계로 정렬된 `stack` 포인터를 계산하는 방식으로 수정.  
  → clone의 검증 조건을 통과하면서, 스레드 스택이 항상 페이지 단위로 정렬되도록 설계.

---

## 핵심 구조

```c
struct proc {
  // ... 기존 필드 ...

  uint64 trapframe_va;         // trapframe 가상주소
  struct trapframe *trapframe; // trampoline.S용 데이터 페이지

  // for thread
  int is_thread;               // 1이면 thread, 0이면 process
  void *thread_stack;          // 유저가 넘긴 스택 포인터
  int exited;                  // 종료 여부 (join용)
  uint64 *shared_sz;           // 모든 스레드가 공유하는 sz 포인터
  int tid;                     // 스레드 ID
  int nexttid;                 // 다음 스레드에 할당할 tid (프로세스가 가짐)
};
```

- `allocthread()`는 부모의 `pagetable`과 `shared_sz`를 공유하면서, 각 스레드에 고유한 `trapframe`과 `tid`를 부여.
- `freeproc()`는 `is_thread` 여부에 따라 **trapframe만 해제할지, pagetable까지 해제할지**를 구분.

---

## 주요 구현 내용 (What I did)

- **커널 스레드 관련**  
  - `allocthread()`로 스레드용 `struct proc` 초기화 (tid, pagetable 공유, trapframe 별도 할당).  
  - `clone()`에서 부모 trapframe 복사, 진입 함수/인자/스택 설정, `trapframe_va` 매핑 후 RUNNABLE로 전환.  
  - `join()`에서 종료된 스레드를 찾아 커널 자원을 회수하고, 유저에게 스택 주소를 돌려준 뒤 free.

- **유저 라이브러리**  
  - `thread_create()`: 2페이지 malloc 후 페이지 정렬된 스택 계산, `clone()` 호출, 실패 시 스택 정리.  
  - `thread_join()`: `join()`으로부터 스택 포인터를 받아 free.

- **메모리 관리(sbrk/growproc)**  
  - `shared_sz` 포인터와 `shared_sz_lock`으로 여러 스레드가 같은 힙 크기를 안전하게 공유.  
  - `growproc()`와 `sys_sbrk()`에서 항상 `*shared_sz`를 기준으로 확장/축소.

- **생명주기 관리(exit/kill/exec)**  
  - `thread_exit()`: 파일/디렉터리 등 공유 자원은 건드리지 않고, 스레드 상태만 ZOMBIE로 전환.  
  - `kill_threads()`: 동일 pagetable을 공유하는 스레드 전부를 killed 상태로 만들고, SLEEPING이면 깨워서 종료 유도.  
  - `exit()`: 스레드인 경우 `thread_exit()`로 위임, 프로세스인 경우 `kill_threads()` 후 스레드들이 모두 ZOMBIE/UNUSED인지 확인한 뒤 자신 정리.  
  - `exec()`: 스레드 환경에서 호출되더라도, 기존 스레드들을 모두 죽이고 정리 완료를 기다린 뒤 새 프로그램으로 교체.

---

## 테스트 결과 (Results)

- `thread_basic`: 스레드 생성/종료/join이 정상 동작하며, sleep을 건 스레드가 마지막에 종료되는지 확인.  
- `thread_inc`: 여러 스레드가 공유 배열에 쓰기 작업을 수행해도 최종 값이 기대한 반복 횟수와 정확히 일치.  
- `thread_fork`: 스레드 내부에서 `fork()` 호출 시, 부모는 주소 공간을 유지하고 자식은 복사된 독립 주소 공간에서 실행됨을 확인.  
- `thread_sbrk`: 한 스레드가 `sbrk()/malloc()`으로 확보한 메모리를 다른 스레드가 정상 접근 가능하며, 모든 스레드에서 `sbrk(0)` 값이 일관됨을 확인.  
- `thread_kill`: 한 스레드가 `kill(getpid())`를 호출했을 때 프로세스 내 모든 스레드가 종료되고, 자원도 정상 해제.  
- `thread_exec`: 스레드가 `exec()`를 호출하면 기존 스레드/메모리 구조가 정리되고, 새 프로그램으로 안전하게 전환됨을 확인.

---

## 배운 점 (What I learned)

- “스레드 = 가벼운 프로세스”가 아니라, **같은 주소 공간을 공유하는 실행 컨텍스트**라는 점을 커널 수준에서 직접 구현하며 이해.  
- `exit / kill / exec / sbrk`처럼 기존에 “프로세스 기준”으로만 생각했던 커널 기능들을, **멀티스레드 관점에서 다시 정의**하는 경험.  
- trapframe, pagetable, 힙 크기, 스레드 스택 등 다양한 자원들이 어떻게 연결되어 있는지를 설계 관점에서 정리해 보면서,  
  **운영체제의 메모리/생명주기 관리에 대한 전체 그림**을 얻을 수 있었음.
