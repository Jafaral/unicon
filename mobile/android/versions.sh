#  versions.sh: what tools.sh and target.sh ask of the Android SDK and Java

MIN_SDK=34                              # the platform and the build tools
no_java="no Java compiler: install a JDK, version 17 or later"

# the highest version in the directory $1 that has the file $1/$2<version>/$3
newest_version() {
   ls "$1" 2>/dev/null | sed -n "s/^$2\([0-9][0-9.]*\)$/\1/p" |
   sort -t. -k1,1n -k2,2n -k3,3n |
   while read -r v
   do
      if test -f "$1/$2$v/$3"; then echo "$v"; fi
   done | tail -1
}

# is that one recent enough?
recent() {
   v=`newest_version "$@"`
   test -n "$v" && test "${v%%.*}" -ge $MIN_SDK
}

# is $1 a Java compiler, version 17 or later?
has_java() {
   v=`"$1" -version 2>&1 | sed -n 's/^javac \([0-9]*\).*/\1/p'`
   test -n "$v" && test "$v" -ge 17
}
