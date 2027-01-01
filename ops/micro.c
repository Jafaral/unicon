/* micro.c: what some calls of Windows cost, in microseconds each */
#define _WIN32_WINNT 0x0A00
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <process.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
static double now(void) { LARGE_INTEGER f, t; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t); return t.QuadPart * 1e6 / f.QuadPart; }
#define T(name, n, stmt) do { double b = 1e18; for (int r = 0; r < 5; r++) { double t = now(); for (int i = 0; i < (n); i++) { stmt; } t = (now() - t) / (n); if (t < b) b = t; } printf("%-44s %10.2f\n", name, b); fflush(stdout); } while (0)
static unsigned __stdcall tf(void *p) { return 0; }
static void *pf(void *p) { return p; }
static void gai(const char *h, const char *s, int flags) { struct addrinfo hi, *r; memset(&hi, 0, sizeof hi); hi.ai_family = AF_UNSPEC; hi.ai_socktype = SOCK_DGRAM; hi.ai_flags = flags; if (getaddrinfo(h, s, &hi, &r) == 0) freeaddrinfo(r); }
static char big[65536];
#define N 2000
static pthread_mutex_t pm = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t pc = PTHREAD_COND_INITIALIZER; static volatile int box;
static void *ppong(void *p) { for (int i = 0; i < N; i++) { pthread_mutex_lock(&pm); while (!box) pthread_cond_wait(&pc, &pm); box = 0; pthread_cond_signal(&pc); pthread_mutex_unlock(&pm); } return NULL; }
static void pping(void) { pthread_t t; pthread_create(&t, NULL, ppong, NULL); for (int i = 0; i < N; i++) { pthread_mutex_lock(&pm); box = 1; pthread_cond_signal(&pc); while (box) pthread_cond_wait(&pc, &pm); pthread_mutex_unlock(&pm); } pthread_join(t, NULL); }
static SRWLOCK sl = SRWLOCK_INIT; static CONDITION_VARIABLE sc = CONDITION_VARIABLE_INIT;
static void *spong(void *p) { for (int i = 0; i < N; i++) { AcquireSRWLockExclusive(&sl); while (!box) SleepConditionVariableSRW(&sc, &sl, INFINITE, 0); box = 0; WakeConditionVariable(&sc); ReleaseSRWLockExclusive(&sl); } return NULL; }
static void sping(void) { pthread_t t; pthread_create(&t, NULL, spong, NULL); for (int i = 0; i < N; i++) { AcquireSRWLockExclusive(&sl); box = 1; WakeConditionVariable(&sc); while (box) SleepConditionVariableSRW(&sc, &sl, INFINITE, 0); ReleaseSRWLockExclusive(&sl); } pthread_join(t, NULL); }
static sem_t s1, s2;
static void *mpong(void *p) { for (int i = 0; i < N; i++) { sem_wait(&s1); sem_post(&s2); } return NULL; }
static void mping(void) { pthread_t t; pthread_create(&t, NULL, mpong, NULL); for (int i = 0; i < N; i++) { sem_post(&s1); sem_wait(&s2); } pthread_join(t, NULL); }
static void blk(size_t n, int pages) { char *p = malloc(n); for (int i = 0; i < pages; i++) p[i * 4096] = 1; free(p); }
int main(void)
{
   WSADATA w; pthread_attr_t a; sem_t s; HANDLE h; LARGE_INTEGER due; FILE *f; FILETIME ft; struct _stat64 st; char buf[300];
   WSAStartup(0x202, &w);
   T("Sleep(1)", 50, Sleep(1));
   h = CreateWaitableTimerExW(NULL, NULL, 2 /* HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
   due.QuadPart = -10000;
   if (h) T("high resolution timer, 1 ms", 50, SetWaitableTimer(h, &due, 0, NULL, NULL, 0); WaitForSingleObject(h, INFINITE));
   T("make and close such a timer", 1000, HANDLE t = CreateWaitableTimerExW(NULL, NULL, 2, TIMER_ALL_ACCESS); CloseHandle(t));
   T("_beginthreadex, wait", 200, HANDLE t = (HANDLE)_beginthreadex(NULL, 0, tf, NULL, 0, NULL); WaitForSingleObject(t, INFINITE); CloseHandle(t));
   T("the same, 64 KB stack reserved", 200, HANDLE t = (HANDLE)_beginthreadex(NULL, 65536, tf, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL); WaitForSingleObject(t, INFINITE); CloseHandle(t));
   T("the same, 1 MB stack committed", 200, HANDLE t = (HANDLE)_beginthreadex(NULL, 1 << 20, tf, NULL, 0, NULL); WaitForSingleObject(t, INFINITE); CloseHandle(t));
   T("pthread_create, join", 200, pthread_t t; pthread_create(&t, NULL, pf, NULL); pthread_join(t, NULL));
   pthread_attr_init(&a); pthread_attr_setstacksize(&a, 1 << 20);
   T("the same, 1 MB stack", 200, pthread_t t; pthread_create(&t, &a, pf, NULL); pthread_join(t, NULL));
   T("sem_init, sem_destroy", 10000, sem_init(&s, 0, 0); sem_destroy(&s));
   sem_init(&s, 0, 0);
   sem_init(&s1, 0, 0); sem_init(&s2, 0, 0);
   T("2000 round trips, pthread_cond", 1, pping());
   T("2000 round trips, CONDITION_VARIABLE", 1, sping());
   T("2000 round trips, sem_t", 1, mping());
   T("malloc, free of 3.2 MB", 200, blk(3272688, 0));
   T("the same, 8 pages touched", 200, blk(3272688, 8));
   T("the same, 32 pages touched", 200, blk(3272688, 32));
   T("sem_post, sem_wait", 100000, sem_post(&s); sem_wait(&s));
   T("getaddrinfo 127.0.0.1, flags 0", 50, gai("127.0.0.1", "29999", 0));
   T("getaddrinfo 127.0.0.1, numeric", 50, gai("127.0.0.1", "29999", AI_NUMERICHOST));
   T("getaddrinfo 127.0.0.1, numeric, service too", 50, gai("127.0.0.1", "29999", AI_NUMERICHOST | AI_NUMERICSERV));
   T("getaddrinfo localhost", 20, gai("localhost", "29999", 0));
   T("getaddrinfo no host, passive", 20, gai(NULL, "29999", AI_PASSIVE));
   T("socket, closesocket (UDP)", 200, closesocket(socket(AF_INET, SOCK_DGRAM, 0)));
   T("socket, closesocket (TCP)", 200, closesocket(socket(AF_INET, SOCK_STREAM, 0)));
   T("fopen w, fclose, unlink", 200, f = fopen("m.tmp", "w"); fclose(f); _unlink("m.tmp"));
   f = fopen("m.tmp", "w"); fclose(f);
   T("fopen r, fclose", 500, f = fopen("m.tmp", "r"); fclose(f));
   T("fopen of no file", 500, f = fopen("no/such", "r"));
   T("_stat64", 500, _stat64("m.tmp", &st));
   T("GetFileAttributes", 500, GetFileAttributesA("m.tmp"));
   f = fopen("m.tmp", "w"); T("fwrite 64 KB, text", 300, fwrite(big, 1, 65536, f)); fclose(f);
   f = fopen("m.tmp", "wb"); T("fwrite 64 KB, binary", 300, fwrite(big, 1, 65536, f)); fclose(f);
   f = fopen("m.tmp", "w"); T("fwrite 12 bytes, text", 100000, fwrite("hello, world", 1, 12, f); putc('\n', f)); fclose(f);
   f = fopen("m.tmp", "wb"); T("fwrite 12 bytes, binary", 100000, fwrite("hello, world", 1, 12, f); putc('\n', f)); fclose(f);
   f = fopen("m.tmp", "wb"); T("the same, no locks", 100000, _fwrite_nolock("hello, world", 1, 12, f); _putc_nolock('\n', f)); fclose(f);
   f = fopen("m.tmp", "wb"); setvbuf(f, NULL, _IOFBF, 65536); T("the same, 64 KB buffer", 100000, _fwrite_nolock("hello, world", 1, 12, f); _putc_nolock('\n', f)); fclose(f);
   _unlink("m.tmp");
   T("GetEnvironmentVariable PATH", 1000, GetEnvironmentVariableA("PATH", buf, 300));
   T("getenv PATH", 1000, getenv("PATH"));
   T("QueryPerformanceCounter", 100000, LARGE_INTEGER q; QueryPerformanceCounter(&q));
   T("GetSystemTimePreciseAsFileTime", 100000, GetSystemTimePreciseAsFileTime(&ft));
   return 0;
}
