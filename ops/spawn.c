/* spawn.c: the median time in ms of N starts of each command given */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
static int cmp(const void *a, const void *b)
{ double x = *(double *)a, y = *(double *)b; return x < y ? -1 : x > y; }
int main(int argc, char **argv)
{
   int i, r, n = 40; LARGE_INTEGER f, a, b; double t[40]; char cmd[2000];
   QueryPerformanceFrequency(&f);
   for (i = 1; i < argc; i++) {
      for (r = 0; r < n; r++) {
         STARTUPINFO si = { sizeof si }; PROCESS_INFORMATION pi;
         snprintf(cmd, sizeof cmd, "%s", argv[i]);
         QueryPerformanceCounter(&a);
         if (!CreateProcess(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi))
            { printf("cannot start %s\n", cmd); break; }
         WaitForSingleObject(pi.hProcess, INFINITE);
         QueryPerformanceCounter(&b);
         CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
         t[r] = (b.QuadPart - a.QuadPart) * 1000.0 / f.QuadPart;
      }
      if (r < n) continue;
      qsort(t, n, sizeof *t, cmp);
      printf("%8.2f ms  (%.2f to %.2f)  %s\n", t[n/2], t[2], t[n-3], argv[i]);
   }
   return 0;
}
