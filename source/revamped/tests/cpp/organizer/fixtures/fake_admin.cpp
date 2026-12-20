// MO2 Revamped: a program that asks Windows to run it as administrator (built as admin.exe by
// coverage.ps1 with admin.manifest embedded) for spawn_test: CreateProcess refuses it with
// ERROR_ELEVATION_REQUIRED when the caller isn't elevated, and it never runs
int main()
{
  return 0;
}
