#!/usr/bin/env bash
# Runs the local Gradle 8.13 distribution with a minimal environment.
# Some shells export very large variables (e.g. MCP configs) that break Gradle's
# launcher script ("xargs: environment is too large for exec"), so strip them.
set -u
JDK_POSIX="/c/Users/zyh13/.jdks/temurin-21"
GRADLE_BIN="/c/Android/gradle/8.13/bin/gradle"
ENV_ARGS=()
for k in HOME USERPROFILE HOMEDRIVE HOMEPATH LOCALAPPDATA APPDATA SYSTEMROOT WINDIR COMSPEC PATHEXT TEMP TMP USERNAME OS PROGRAMDATA PROGRAMFILES; do
  v="${!k:-}"
  if [ -n "$v" ]; then ENV_ARGS+=("$k=$v"); fi
done
export JAVA_HOME="$JDK_POSIX"
export GRADLE_USER_HOME="${GRADLE_USER_HOME:-C:/Users/zyh13/.gradle}"
exec env -i "${ENV_ARGS[@]}" \
  JAVA_HOME="$JAVA_HOME" \
  GRADLE_USER_HOME="$GRADLE_USER_HOME" \
  PATH="$JDK_POSIX/bin:/c/Android/gradle/8.13/bin:/usr/bin:/bin" \
  "$GRADLE_BIN" "$@"
