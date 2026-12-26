/* Native entry point for the embedded Linux installer. The archive follows
   the ELF, so the file manager can launch it without a script association. */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    char path[PATH_MAX + 1];
    ssize_t n = readlink("/proc/self/exe", path, PATH_MAX);
    if (n <= 0 || n >= PATH_MAX) {
        perror("MO2 Revamped");
        return 1;
    }
    path[n] = 0;
    char **args = calloc((size_t)argc + 3, sizeof *args);
    if (!args)
        return 1;
    args[0] = "/usr/bin/python3";
    args[1] = "-I";
    args[2] = path;
    for (int i = 1; i < argc; ++i)
        args[i + 2] = argv[i];
    execv(args[0], args);
    perror("MO2 Revamped - Python 3");
    execlp("zenity", "zenity", "--error", "--text=MO2 Revamped necesita Python 3 en /usr/bin/python3.", (char *)0);
    return 1;
}
