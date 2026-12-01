# stop_tree <msys pid>: terminates a background process started from this shell, and its children.
# MSYS `kill` does not stop native Windows programs (cli_run.exe), so use taskkill on the Windows PID.
stop_tree() {
  WINPID=$(cat "/proc/$1/winpid" 2>/dev/null)
  if [ -n "$WINPID" ]; then
    taskkill //PID "$WINPID" //T //F >/dev/null 2>&1
  fi
  kill "$1" 2>/dev/null
}
