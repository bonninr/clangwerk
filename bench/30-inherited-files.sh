#!/bin/bash
# Test that the server does not keep files of its caller open
# Environment: CWK
cwk=${CWK:-cwk} d=$(mktemp -d); cd "$d" || exit 1
printf 'int main() { return 0; }\n' > a.cc
( exec 9> lock; flock 9; exec 10> >(cat > /dev/null; touch ended); "$cwk" -o app -- a.cc && ./app ) || { echo "no build"; exit 1; }
sleep 0.5; bad=0
flock -n lock true && echo "lock: free" || { echo "lock: HELD"; bad=1; }
[ -e ended ] && echo "pipe: closed" || { echo "pipe: HELD"; bad=1; }
printf 'int main() { return 0; } // again\n' > a.cc; "$cwk" -o app -- a.cc && ./app && echo "second build: right" || bad=1
"$cwk" -stop; cd /; rm -rf "$d"; exit $bad
