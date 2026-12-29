<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/banner-dark.svg">
  <img src="assets/banner-light.svg" alt="threadHive: threads for Linux, built from scratch in C" width="100%">
</picture>

[![Language: C](https://img.shields.io/badge/language-C-2457d6)](one_one/mythread.c)
[![Platform: Linux x86-64](https://img.shields.io/badge/platform-Linux%20x86--64-0b7a75)](#quick-start)
[![Models: 3](https://img.shields.io/badge/models-1:1%20%7C%20M:1%20%7C%20M:N-7a3fc4)](#the-three-models)
[![License: MIT](https://img.shields.io/badge/license-MIT-c2410c)](LICENSE)

[Architecture](#architecture) ·
[Models](#the-three-models) ·
[Thread switch](#how-a-thread-switch-works) ·
[Quick start](#quick-start) ·
[API](#api) ·
[Tests](#tests) ·
[Code map](#code-map) ·
[Limits](#limits)

</div>

**threadHive** is a small threading library for Linux. It does not use pthreads: threads are created with `clone()`, switched with `setjmp`/`longjmp` and timer signals, and protected by a hand-written spinlock.

Operating systems books describe three ways to map user threads to kernel threads. threadHive implements all three behind the same functions, so you can run one program on each model and compare them.

## Architecture

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/architecture-dark.svg">
  <img src="assets/architecture-light.svg" alt="Your program calls one API. In one_one, each user thread has its own kernel thread. In many_one, a scheduler runs all user threads on one kernel thread. In many_many, several kernel threads, each with a scheduler, share the user threads." width="100%">
</picture>

A **user thread** is what your program creates. A **kernel thread** is what Linux can run on a CPU core. The three models differ only in how they connect the two.

## The three models

| | [`one_one`](one_one) | [`many_one`](many_one) | [`many_many`](many_many) |
|---|---|---|---|
| **Kernel threads** | One for each user thread | One in total | 3 by default, you can choose |
| **Who switches threads** | Linux | The library, every 200 µs | The library, one kernel thread every 100 µs |
| **Uses several CPU cores** | Yes | No | Yes |
| **A thread blocks in `read()`** | Only that thread waits | All threads wait | One kernel thread waits |

<details>
<summary><b>one_one</b>: how it works</summary>
<br>

1. `thread_create` allocates a 16 KB stack with a guard page below it, so a stack overflow crashes instead of damaging other memory.
2. It adds the thread to a linked list and starts it with `clone()`.
3. Linux schedules it like any other kernel thread.
4. `thread_join` waits until the thread is marked as finished and passes on its return value.

</details>

<details>
<summary><b>many_one</b>: how it works</summary>
<br>

1. Every user thread has its own stack and a saved position (`jmp_buf`) in a linked list. The first two entries are the scheduler and `main`.
2. A timer sends `SIGALRM` after 200 µs. The signal handler saves the running thread and jumps to the scheduler.
3. The scheduler goes through the list in a circle (round robin) and continues the next thread that is ready.
4. While a thread holds a lock, `SIGALRM` is blocked, so it cannot be switched out halfway.

</details>

<details>
<summary><b>many_many</b>: how it works</summary>
<br>

1. The first calls to `thread_create` also start the kernel threads. Each one runs its own scheduler. `main` keeps its original kernel thread.
2. All schedulers take user threads from one shared list. A lock makes sure that no thread is taken twice.
3. Every 100 µs, `SIGALRM` arrives on any thread. Its handler sends `SIGUSR1` to the next kernel thread in the circle.
4. That kernel thread saves its user thread and goes back to its own scheduler. The user thread may continue on a different kernel thread later.

</details>

## How a thread switch works

This is `many_one`. `many_many` does the same on each of its kernel threads.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/switch-dark.svg">
  <img src="assets/switch-light.svg" alt="Thread A runs for 200 microseconds. SIGALRM arrives, setjmp saves thread A, the scheduler picks thread B, and longjmp continues it. Then the same happens from B to C." width="100%">
</picture>

`setjmp` stores the registers of the running thread, including its stack pointer. `longjmp` loads the registers of another thread, which then continues exactly where it stopped.

## Quick start

You need Linux on x86-64 and `gcc`.

```bash
git clone https://github.com/Sanketkhaire/user-threads.git
cd user-threads
```

Save this as `main.c`:

```c
#include <stdio.h>
#include "mythread.h"
#include "lock.h"

spinlock lock;
long counter;

void worker(void *arg) {
    for (int i = 0; i < 100000; i++) {
        thread_lock(&lock);
        counter++;
        thread_unlock(&lock);
    }
}

int main() {
    mythread_t t[4];
    initlock(&lock);

    for (int i = 0; i < 4; i++)
        thread_create(&t[i], NULL, worker, NULL);
    for (int i = 0; i < 4; i++)
        thread_join(&t[i], NULL);

    printf("counter = %ld\n", counter);
}
```

Choose a model by choosing its folder:

```bash
MODEL=many_many        # or one_one, many_one
cc main.c $MODEL/mythread.c $MODEL/lock.c -I $MODEL -o main
./main                 # counter = 400000
```

## API

| Function | What it does |
|---|---|
| `int thread_create(mythread_t *t, void *attr, void *func, void *arg)` | Starts a thread that runs `func(arg)`. `attr` is not used, so pass `NULL`. |
| `int thread_join(mythread_t *t, void **retval)` | Waits for a thread and stores the value it gave to `thread_exit`. |
| `void thread_exit(void *retval)` | Ends the calling thread. In `main`, it waits for all other threads and then ends the program. |
| `int thread_kill(mythread_t *t, int sig)` | Sends a signal to a thread. |
| `void initlock(spinlock *lk)` | Prepares a lock. Call it once before you use the lock. |
| `void thread_lock(spinlock *lk)` | Takes the lock, and waits if another thread holds it. |
| `void thread_unlock(spinlock *lk)` | Releases the lock. |
| `void mythread_setkthreads(int n)` | Only in `many_many`: sets the number of kernel threads. Call it before you create threads. |

`thread_create`, `thread_join` and `thread_kill` return 0 if they succeed and -1 if they fail.

## Tests

```bash
bash runall.sh
```

For each model, this runs three programs:

| Test | What it covers |
|---|---|
| `libraryFunctionsTest.c` | Create, join, exit, lock and kill |
| `matrixMultiTest.c` | One thread per matrix row, for several matrix sizes |
| `sync_test.c` | Three threads that add to one shared counter under a lock |

`Terminated` at the end of the first `one_one` test is expected. That test sends `SIGTERM`, which ends the whole program in this model.

## Code map

| To read about | `one_one` | `many_one` | `many_many` |
|---|---|---|---|
| Creating a thread | [`thread_create`](one_one/mythread.c#L58) | [`thread_create`](many_one/mythread.c#L200) | [`thread_create`](many_many/mythread.c#L197) |
| Scheduler | Linux | [`scheduler`](many_one/mythread.c#L117) | [`scheduler`](many_many/mythread.c#L138) |
| Timer signal | None | [`sig_handler`](many_one/mythread.c#L90) | [`sig_handler`](many_many/mythread.c#L114), [`sig_handler2`](many_many/mythread.c#L92) |
| Waiting for a thread | [`thread_join`](one_one/mythread.c#L98) | [`thread_join`](many_one/mythread.c#L239) | [`thread_join`](many_many/mythread.c#L256) |
| Spinlock | [`lock.c`](one_one/lock.c) | [`lock.c`](many_one/lock.c) | [`lock.c`](many_many/lock.c) |
| Tests | [`testing/`](one_one/testing) | [`testing/`](many_one/testing) | [`testing/`](many_many/testing) |

## Limits

threadHive is a university project that shows how threads work inside. For real programs, use pthreads.

- It runs only on x86-64, because the lock and the thread switch use assembly.
- A waiting thread keeps checking in a loop, so it uses CPU time.
- The memory of finished threads is not freed.
- `many_one` and `many_many` need `SIGALRM`, and `many_many` also needs `SIGUSR1`. Programs should not use these signals.
- Build `many_one` and `many_many` without `-O2`. On Ubuntu, a safety check in the C library stops them otherwise.
- If several threads call `printf`, put a lock around it.

## Contributors

[Abhishek Dharmadhikari](https://github.com/abhi25072002) and [Sanket Khaire](https://github.com/Sanketkhaire)

## License

[MIT](LICENSE)
