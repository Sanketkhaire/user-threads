//Helpers shared by all tests. Every test ends with finish(), so a failed check gives a non-zero exit code.
//runall.sh also looks for the last line that finish() prints, because a broken library can end the program with exit code 0.
#ifndef TEST_UTIL_H
#define TEST_UTIL_H

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
#include <sys/types.h>
#include "../one_one/testing/colors.h"

#define TEST_FINISHED "Test finished\n"

static int failures = 0;

//finish() skips this, so it runs only if a broken library ends the program too early
static void ended_too_early(){
    printf(ERROR"\tFAIL: the program ended before the test was finished\n"NONE);
    fflush(stdout);
    _exit(1);
}

//print each line at once, so that output is not lost if the test crashes
__attribute__((constructor)) static void prepare_test(){
    setvbuf(stdout, NULL, _IOLBF, 0);
    atexit(ended_too_early);
}

static inline double now(){
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

//keeps the thread busy for some time. sleep() is avoided because the many_one timer interrupts it.
static inline void busy(double seconds){
    double end = now() + seconds;
    while(now() < end);
}

//waits until the first n flags are set, returns 0 if that takes too long
static inline int wait_for_all(volatile int *flags, int n, double seconds){
    double end = now() + seconds;
    for(int i = 0; i < n; i++){
        while(!flags[i]){
            if(now() > end) return 0;
        }
    }
    return 1;
}

static inline void check(int ok, const char *what){
    if(ok){
        printf(SUCCESS"\tPASS: %s\n"NONE, what);
    }
    else{
        printf(ERROR"\tFAIL: %s\n"NONE, what);
        failures++;
    }
}

static inline void finish(){
    printf(TEST_FINISHED);
    fflush(stdout);
    _exit(failures ? 1 : 0);
}

#endif
