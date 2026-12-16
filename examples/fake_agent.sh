#!/bin/sh
# Pretends to be a coding agent: works, asks a question, then finishes.
# usage: fake_agent.sh [seconds per step]
pause=${1:-2}
for step in "Reading login.cpp" "Planning the fix" "Editing login.cpp"; do
    echo "$step..."
    sleep "$pause"
done
printf 'Apply this edit? (y/n) '
read -r answer
if [ "$answer" = "y" ]; then
    echo "Edit applied."
else
    echo "Edit rejected."
    exit 2
fi
