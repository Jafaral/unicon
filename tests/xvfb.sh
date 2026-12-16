#!/bin/sh
#
# xvfb.sh command [arg ...]
#
# Run a command on an Xvfb server of its own, and stop the server when the
# command ends.  The server picks a free display number itself, so any
# number of these can run at once.  The command's exit status is kept.
#

tmp=$(mktemp "${TMPDIR:-/tmp}/xvfb.XXXXXX") || exit 1
Xvfb -displayfd 3 -nolisten tcp -screen 0 1280x1024x24 \
   3>"$tmp" </dev/null >"$tmp.log" 2>&1 &
pid=$!
trap 'kill $pid 2>/dev/null; rm -f "$tmp" "$tmp.log"' EXIT
trap 'exit 130' INT TERM

# the server writes its display number when it is ready
n=0
until [ -s "$tmp" ]; do
   if ! kill -0 $pid 2>/dev/null || [ $n -ge 300 ]; then
      echo "Xvfb did not start:" >&2
      cat "$tmp.log" >&2
      exit 1
   fi
   sleep 0.1
   n=$((n + 1))
done

DISPLAY=:$(head -n 1 "$tmp")
export DISPLAY
"$@"
