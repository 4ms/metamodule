// #define GCC_OPTIMIZE_OFF __attribute__((optimize("-O0")))
#include <stdio.h>

__attribute__((used)) void _init(void) {
}

__attribute__((used)) void _fini(void) {
}

__attribute__((used)) void _exit(int x) {
	puts("_exit\n");
	while (1)
		;
}

__attribute__((used)) int _kill(int x) {
	puts("_kill\n");
	return -1;
}

__attribute__((used)) int _getpid() {
	return -1;
}

#if !defined(CORE_CA35) && !defined(CORE_CA53) // MP2's A35 and prox's A53s keep errno per process (system/reent_ca35.cc, reent_ca53.cc)
__attribute__((used)) int *__errno() {
	static int errno = 0;
	return &errno;
}
#endif

void *__dso_handle = (void *)&__dso_handle;
