/*
 * tm - tm STDIN STDOUT CMD [ARG...]: run CMD with its standard input and
 * output in files, and write one line: the wall time in seconds, the peak
 * memory in KB (0 where the system does not say) and the exit status.
 * A program that runs for LIMIT seconds is stopped, with status 999.
 */
#define LIMIT 120
#ifdef _WIN32
#define _WIN32_WINNT 0x0601
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <psapi.h>

int main(int argc, char **argv)
{
   SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
   STARTUPINFOA si;
   PROCESS_INFORMATION pi;
   PROCESS_MEMORY_COUNTERS pmc;
   LARGE_INTEGER a, b, f;
   DWORD st = 0;
   char cmd[8192] = "", *p;
   int i;

   if (argc < 4)
      return 2;
   /* Unicon finds its program only by a path with backslashes */
   for (p = argv[3]; *p; p++)
      if (*p == '/')
         *p = '\\';
   for (i = 3; i < argc; i++) {
      if (strlen(cmd) + strlen(argv[i]) + 4 > sizeof cmd)
         return 2;
      strcat(strcat(strcat(cmd, "\""), argv[i]), "\" ");
      }
   memset(&si, 0, sizeof si);
   si.cb = sizeof si;
   si.dwFlags = STARTF_USESTDHANDLES;
   si.hStdInput = CreateFileA(argv[1], GENERIC_READ, FILE_SHARE_READ, &sa,
                              OPEN_EXISTING, 0, NULL);
   si.hStdOutput = CreateFileA(argv[2], GENERIC_WRITE, FILE_SHARE_READ, &sa,
                               CREATE_ALWAYS, 0, NULL);
   si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
   QueryPerformanceFrequency(&f);
   QueryPerformanceCounter(&a);
   if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
      fprintf(stderr, "tm: cannot run %s (%lu)\n", cmd, GetLastError());
      return 1;
      }
   if (WaitForSingleObject(pi.hProcess, LIMIT * 1000) == WAIT_TIMEOUT) {
      TerminateProcess(pi.hProcess, 999);
      WaitForSingleObject(pi.hProcess, INFINITE);
      }
   QueryPerformanceCounter(&b);
   GetExitCodeProcess(pi.hProcess, &st);
   memset(&pmc, 0, sizeof pmc);
   GetProcessMemoryInfo(pi.hProcess, &pmc, sizeof pmc);
   printf("%.4f %lu %lu\n", (double)(b.QuadPart - a.QuadPart) / f.QuadPart,
          (unsigned long)(pmc.PeakWorkingSetSize / 1024), st);
   return 0;
}
#else
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static volatile pid_t child;
static volatile sig_atomic_t late;

static void stop(int sig)
{
   (void)sig;
   late = 1;
   kill(child, SIGKILL);
}

int main(int argc, char **argv)
{
   struct timeval a, b;
   long kb = 0;
   int st;
   pid_t p;

   if (argc < 4)
      return 2;
   gettimeofday(&a, NULL);
   if ((p = fork()) == 0) {
      int i = open(argv[1], O_RDONLY);
      int o = open(argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0644);
      if (i < 0 || o < 0 || dup2(i, 0) < 0 || dup2(o, 1) < 0)
         _exit(126);
      execv(argv[3], argv + 3);
      _exit(127);
      }
   if (p < 0)
      return 1;
   child = p;
   signal(SIGALRM, stop);
   alarm(LIMIT);
   while (waitpid(p, &st, 0) < 0)
      if (!late)
         return 1;
   gettimeofday(&b, NULL);
#ifndef __HAIKU__
   {
   struct rusage ru;
   getrusage(RUSAGE_CHILDREN, &ru);
   kb = ru.ru_maxrss;
#ifdef __APPLE__
   kb /= 1024;
#endif
   }
#endif
   printf("%.4f %ld %d\n",
          (double)(b.tv_sec - a.tv_sec) + (b.tv_usec - a.tv_usec) / 1e6, kb,
          late ? 999 : WIFEXITED(st) ? WEXITSTATUS(st) : 1000 + WTERMSIG(st));
   return 0;
}
#endif
