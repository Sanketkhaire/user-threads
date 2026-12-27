#define _GNU_SOURCE
#include <sys/time.h>
#include "../../testing/test_util.h"
#include "colors.h"
#include "../mythread.h"

//testing to be done for 30, 50,80,100,1000
int ndim;

int **matrixA, **matrixB;
int **matrixC;        //result of the threads
int **expected;       //result without threads
volatile int *row_done;

void populate_matrices(){
    matrixA=(int **)malloc(sizeof(int *)*ndim);
    matrixB=(int **)malloc(sizeof(int *)*ndim);
    matrixC=(int **)malloc(sizeof(int *)*ndim);
    expected=(int **)malloc(sizeof(int *)*ndim);
    row_done=(int *)calloc(ndim, sizeof(int));
    for(int i = 0; i < ndim; i++){
        matrixA[i] =(int *)malloc(sizeof(int)*ndim);
        matrixB[i] =(int *)malloc(sizeof(int)*ndim);
        matrixC[i] =(int *)malloc(sizeof(int)*ndim);
        expected[i] =(int *)malloc(sizeof(int)*ndim);
        for(int j = 0; j < ndim; j++){
            matrixA[i][j] = rand()%6;
            matrixB[i][j] = rand()%10;
            matrixC[i][j] = 0;
            expected[i][j] = 0;
        }
    }
    return;
}

double my_clock(void) {
  struct timeval t;
  gettimeofday(&t, NULL);
  return (1.0e-6*t.tv_usec + t.tv_sec);
}

void matrix_mul_without_threads(){
   for (int i = 0; i < ndim; i++) {
       for (int j = 0; j < ndim; j++){ 
           for (int k = 0; k < ndim; k++) {
               expected[i][j] += matrixA[i][k] * matrixB[k][j];
           }
       }
   }
   return; 
}


void *matrix_th(void *args){
    long i = (long)args; //each thread gets its own row
    for (int j = 0; j < ndim; j++)
      for (int k = 0; k < ndim; k++)
        matrixC[i][j] += matrixA[i][k] * matrixB[k][j];
    row_done[i] = 1;
    return NULL;
}

void matrix_mul_with_threads(){
    mythread_t threads[ndim];
    for(long i=0;i<ndim;i++){
        thread_create(&threads[i],NULL,matrix_th,(void *)i);
    }
    for(int i=0;i<ndim;i++){
        thread_join(&threads[i],NULL);
    }
    return;
}

int count_unfinished_rows(){
    int unfinished = 0;
    for(int i = 0; i < ndim; i++){
        if(!row_done[i]) unfinished++;
    }
    return unfinished;
}

int count_wrong_cells(){
    int wrong = 0;
    for(int i = 0; i < ndim; i++){
        for(int j = 0; j < ndim; j++){
            if(matrixC[i][j] != expected[i][j]) wrong++;
        }
    }
    return wrong;
}

int main(int argc, char *argv[]){
    ndim = argc > 1 ? atoi(argv[1]) : 0;
    if(ndim < 1 || ndim > 1000){
        printf("Usage: %s size (1 to 1000)\n", argv[0]);
        return 2;
    }
    populate_matrices();
    double start_time, end_time;
    printf(BYELLOW"\tMatrix multiplication(Dimension): %d * %d \n"NONE, ndim, ndim);
    start_time = my_clock();
    matrix_mul_with_threads();
    end_time = my_clock();
    //count now: threads that thread_join did not wait for may still finish later
    int unfinished = count_unfinished_rows();
    printf(WHITE"\tTime Required with MultiThreading:%lf seconds\n"NONE, end_time-start_time);

    start_time = my_clock();
    matrix_mul_without_threads();
    end_time = my_clock();
    printf(WHITE"\tTime Required withOut MultiThreading:%lf seconds\n"NONE, end_time-start_time);

    printf(WHITE"\t%d of %d rows were unfinished after thread_join\n"NONE, unfinished, ndim);
    check(unfinished == 0, "all rows are finished after thread_join");
    wait_for_all(row_done, ndim, 5);
    check(count_wrong_cells() == 0, "the result matches the one without threads");
    finish();
}
