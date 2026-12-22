// Build helper: writes version.h (timestamp version) into the current folder.
#include <windows.h>
#include <stdio.h>

int main() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    FILE* f = NULL;
    if (fopen_s(&f, "version.h", "w")) return 1;
    fprintf(f, "#define APP_VER_NUM %u,%u,%u,%u\n", t.wYear, t.wMonth * 100u + t.wDay, t.wHour * 100u + t.wMinute, t.wSecond);
    fprintf(f, "#define APP_VER_STR \"%04u.%02u.%02u.%02u%02u%02u\"\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    fclose(f);
    return 0;
}
