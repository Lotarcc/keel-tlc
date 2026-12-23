// keelctl: Keel's command line. The work is in src/manager; this is the part that has a console.
#include "cli.h"
#include "util.h"
#include <windows.h>
#include <cstdio>
#include <io.h>

static bool ask(const std::string& question) {
    fprintf(stderr, "%s [y/N] ", question.c_str());
    wchar_t b[16]{};
    DWORD n = 0;
    ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), b, 15, &n, nullptr);
    return n && (b[0] == L'y' || b[0] == L'Y');
}
int wmain(int c, wchar_t** v) {
    const UINT was = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
    manager::World world{manager::Places::of_this_pc()};
    if (_isatty(_fileno(stdin))) world.ask = ask;
    auto r = manager::command_line({v + 1, v + c}, std::move(world));
    fwrite(r.out.data(), 1, r.out.size(), stdout);
    fwrite(r.err.data(), 1, r.err.size(), stderr);
    fflush(stdout);
    if (was) SetConsoleOutputCP(was);
    return r.code;
}
