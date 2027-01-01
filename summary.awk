# Read the runs that run.sh wrote.  For each program, print the median
# time and the peak memory of both versions, the speed (old time over new
# time) and the memory (new peak over old peak), and at the end the
# geometric means.

function median(v, p,   n, i, j, t, a) {
   n = count[v, p]
   for (i = 1; i <= n; i++) a[i] = time[v, p, i]
   for (i = 2; i <= n; i++) {
      t = a[i]
      for (j = i - 1; j >= 1 && a[j] > t; j--) a[j + 1] = a[j]
      a[j + 1] = t
      }
   return n % 2 ? a[(n + 1) / 2] : (a[n / 2] + a[n / 2 + 1]) / 2
}

$1 == "run" {
   if (!($2 in seen)) { seen[$2] = 1; name[++np] = $2 }
   time[$3, $2, ++count[$3, $2]] = $5
   if ($6 > peak[$3, $2]) peak[$3, $2] = $6
   if ($7 != 0) failed[$2, $3] = "exit status " $7 " (" $3 ")"
   next
   }
$1 == "different" { bad[$2] = "different output"; next }
$1 == "untranslated" { bad[$2] = "not translated (" $3 ")"; next }
{ print }

END {
   printf "%-14s %9s %9s %7s %9s %9s %7s\n", "program", "old s", "new s",
      "speed", "old MB", "new MB", "memory"
   for (i = 1; i <= np; i++) {
      p = name[i]
      if ((p, "old") in failed || (p, "new") in failed) {
         printf "%-14s %s %s\n", p, failed[p, "old"], failed[p, "new"]
         continue
         }
      if (p in bad) { printf "%-14s %s\n", p, bad[p]; continue }
      o = median("old", p); n = median("new", p)
      if (o <= 0 || n <= 0) { printf "%-14s no time\n", p; continue }
      ls += log(o / n); ns++
      mo = peak["old", p]; mn = peak["new", p]
      if (mo > 0 && mn > 0) { lm += log(mn / mo); nm++ }
      printf "%-14s %9.3f %9.3f %7.2f %9.1f %9.1f %7.2f\n", p, o, n, o / n,
         mo / 1024, mn / 1024, (mo > 0 ? mn / mo : 0)
      }
   if (ns) printf "MEAN of %d: speed %.2f", ns, exp(ls / ns)
   if (nm) printf ", memory %.2f", exp(lm / nm)
   if (ns) printf "\n"
   }
