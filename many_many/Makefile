.PHONY: clean
try: testing/libraryFunctionsTest.c mythread.c lock.c
	cc testing/libraryFunctionsTest.c mythread.c lock.c -o try
answer: testing/matrixMultiTest.c mythread.c lock.c
	cc testing/matrixMultiTest.c mythread.c lock.c -o answer
sync: testing/sync_test.c mythread.c lock.c
	cc testing/sync_test.c mythread.c lock.c -o sync
clean:
	rm -f try answer sync
