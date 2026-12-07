// usvfs_bench: end-to-end timings of usvfs on a generated mod list.
//
//   usvfs_bench gen  <root> <mods> <filesPerMod> <dirsPerMod> <realFiles>
//   usvfs_bench run  <root> <repeat> <logLevel:debug|info|warning|error> <out.json>
//   usvfs_bench child <root> <repeat> <out.json>       (started hooked by "run")
//
// USVFS_BENCH_BATCH=1 links the whole list with one usvfsVirtualLinkDirectoriesStatic()
// call instead of one usvfsVirtualLinkDirectoryStatic() per mod.
//
// A real instance, read only, instead of a generated one ("run" then only puts an
// empty overwrite folder in <root>):
//   USVFS_BENCH_MODLIST=<profile>\modlist.txt   the enabled mods (+), in its order
//   USVFS_BENCH_MODS=<instance>\mods            where they are
//   USVFS_BENCH_DATA=<game>\Data                the real Data folder
//   USVFS_BENCH_EXPECTED=<n>                    entries the scan must find, instead of
//                                               walking every mod first to count them
// USVFS_BENCH_PHASES=a,b,... runs only those phases of the child.
// USVFS_BENCH_POOL=<n> makes "gen" spread the mods' files over n folders (300).
//
// "gen" writes <root>\game\Data with some real files and <root>\mods\mNNNN, each mod
// with files spread over directories that many mods share, and a part of the names
// overriding those of lower mods, as a real list does. "run" links the mods into
// Data as Mod Organizer does (one recursive static link per mod, the last one wins,
// plus Overwrite as the create target), times that, starts itself hooked and the
// child times directory scans, attribute queries and opens over the virtual Data.
// Every count is checked against what the folders hold.

#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <usvfs.h>

namespace sfs = std::filesystem;

namespace
{

double nowMs()
{
  static const double freq = [] {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return static_cast<double>(f.QuadPart);
  }();
  LARGE_INTEGER c;
  QueryPerformanceCounter(&c);
  return static_cast<double>(c.QuadPart) * 1000.0 / freq;
}

std::wstring upper(std::wstring s)
{
  for (auto& c : s) {
    c = static_cast<wchar_t>(towupper(c));
  }
  return s;
}

std::wstring envW(const wchar_t* name)
{
  wchar_t buffer[1024]{};
  const DWORD n = GetEnvironmentVariableW(name, buffer, 1024);
  return n > 0 && n < 1024 ? std::wstring(buffer, n) : std::wstring();
}

// directories of the shared pool, as in a game's Data folder
std::wstring poolDir(int i)
{
  static const wchar_t* tops[] = {L"meshes", L"textures", L"scripts", L"sound",
                                  L"interface"};
  return std::wstring(tops[i % 5]) + L"\\cat" + std::to_wstring((i / 5) % 12) +
         L"\\sub" + std::to_wstring(i / 60);
}

void writeFile(const sfs::path& p, const std::string& content)
{
  sfs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << content;
}

int gen(const sfs::path& root, int mods, int filesPerMod, int dirsPerMod, int realFiles)
{
  sfs::remove_all(root);
  // USVFS_BENCH_POOL=<n> spreads the files over n folders (1: every mod's files in one
  // folder, as Baldur's Gate 3's .pak mods)
  const std::wstring pool = envW(L"USVFS_BENCH_POOL");
  const int poolSize      = pool.empty() ? 300 : std::max(1, _wtoi(pool.c_str()));
  for (int i = 0; i < realFiles; ++i) {
    writeFile(root / L"game" / L"Data" / poolDir(i % poolSize) /
                  (L"vanilla" + std::to_wstring(i) + L".dat"),
              "real");
  }
  sfs::create_directories(root / L"game" / L"Data");
  sfs::create_directories(root / L"overwrite");
  for (int m = 0; m < mods; ++m) {
    const sfs::path mod = root / L"mods" / (L"m" + std::to_wstring(10000 + m));
    for (int f = 0; f < filesPerMod; ++f) {
      const int dir = (m * 7 + f % dirsPerMod * 13) % poolSize;
      // a quarter of the names are shared with the mod below, which they override
      const int owner = (f % 4 == 0 && m > 0) ? m - 1 : m;
      std::wstring name = L"f" + std::to_wstring(owner) + L"_" + std::to_wstring(f);
      // some names in another case than the mod below spells them
      if (owner != m && f % 8 == 0) {
        name = upper(name);
      }
      writeFile(mod / poolDir(dir) / (name + L".nif"), "mod" + std::to_string(m));
    }
    if (m % 10 == 0) {
      writeFile(mod / L"SKSE" / L"Plugins" / (L"plugin" + std::to_wstring(m) + L".dll"),
                "dll");
    }
    if (m % 3 == 0) {
      writeFile(mod / (L"Mod" + std::to_wstring(m) + L".esp"), "esp");
    }
  }
  std::printf("generated %d mods x %d files in %S\n", mods, filesPerMod,
              root.c_str());
  return 0;
}

// what the virtual Data must list: per directory (upper case relative path), the set
// of upper case names, directories included
using Expected = std::map<std::wstring, std::set<std::wstring>>;

void addTree(const sfs::path& base, Expected& expected)
{
  if (!sfs::exists(base)) {
    return;
  }
  expected[L""];
  for (auto it = sfs::recursive_directory_iterator(
           base, sfs::directory_options::skip_permission_denied);
       it != sfs::recursive_directory_iterator(); ++it) {
    const sfs::path rel    = sfs::relative(it->path(), base);
    const std::wstring up = upper(rel.parent_path().wstring());
    expected[up == L"." ? L"" : up].insert(upper(rel.filename().wstring()));
    if (it->is_directory()) {
      expected[upper(rel.wstring())];
    }
  }
}

std::atomic<bool> g_stopLog{false};
std::atomic<int> g_logWarnings{0};
std::atomic<int> g_logErrors{0};
std::atomic<long long> g_logLines{0};
// times the redirection tree ran out of shared memory and moved to a bigger block
std::atomic<int> g_treeGrowths{0};

void drainLog()
{
  std::vector<char> buffer(64 * 1024);
  while (!g_stopLog) {
    while (usvfsGetLogMessages(buffer.data(), buffer.size(), false)) {
      ++g_logLines;
      const std::string line(buffer.data());
      if (line.find("ran out of memory in tree") != std::string::npos &&
          line.find("inv_") == std::string::npos) {
        ++g_treeGrowths;
      }
      if (line.find(" size now ") != std::string::npos) {
        std::printf("usvfs: %s\n", line.c_str());
      }
      if (line.find("[W]") != std::string::npos ||
          line.find("warning") != std::string::npos) {
        if (g_logWarnings++ < 20) {
          std::printf("usvfs: %s\n", line.c_str());
        }
      } else if (line.find("[E]") != std::string::npos ||
                 line.find("error") != std::string::npos) {
        if (g_logErrors++ < 20) {
          std::printf("usvfs: %s\n", line.c_str());
        }
      }
    }
    Sleep(5);
  }
}

LogLevel parseLevel(const std::string& s)
{
  if (s == "debug")
    return LogLevel::Debug;
  if (s == "warning")
    return LogLevel::Warning;
  if (s == "error")
    return LogLevel::Error;
  return LogLevel::Info;
}

size_t processMemory()
{
  PROCESS_MEMORY_COUNTERS_EX pmc{};
  pmc.cb = sizeof(pmc);
  using Fn          = BOOL(WINAPI*)(HANDLE, PPROCESS_MEMORY_COUNTERS, DWORD);
  static Fn getInfo = reinterpret_cast<Fn>(
      GetProcAddress(LoadLibraryW(L"psapi.dll"), "GetProcessMemoryInfo"));
  if (getInfo) {
    getInfo(GetCurrentProcess(), reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&pmc),
            sizeof(pmc));
  }
  return pmc.PrivateUsage;
}

// ---- a small sampling profiler for the child, x64 only ----
//
// USVFS_BENCH_PROFILE=<phase> samples the main thread every millisecond while that
// phase runs, unwinding its stack with RtlVirtualUnwind (no dbghelp while sampling, as
// the hooks may hold locks dbghelp would want), and writes the functions with the
// most inclusive and exclusive samples to <out>.profile.txt.
#if defined(_M_X64)

struct Sampler
{
  static constexpr int DEPTH = 48;
  struct Sample
  {
    int n;
    DWORD64 pc[DEPTH];
  };
  HANDLE target = nullptr;
  std::atomic<bool> stop{false};
  std::vector<Sample> samples;
  std::thread thread;

  void start()
  {
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(),
                    &target, 0, FALSE, DUPLICATE_SAME_ACCESS);
    samples.reserve(200000);
    timeBeginPeriodish();
    thread = std::thread([this] {
      while (!stop) {
        Sleep(1);
        if (SuspendThread(target) == static_cast<DWORD>(-1)) {
          continue;
        }
        CONTEXT ctx{};
        ctx.ContextFlags = CONTEXT_FULL;
        if (GetThreadContext(target, &ctx) && samples.size() < samples.capacity()) {
          Sample s{};
          for (; s.n < DEPTH && ctx.Rip != 0; ++s.n) {
            s.pc[s.n] = ctx.Rip;
            DWORD64 base = 0;
            PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &base, nullptr);
            if (!fn) {
              ctx.Rip = *reinterpret_cast<DWORD64*>(ctx.Rsp);
              ctx.Rsp += 8;
            } else {
              PVOID handler;
              DWORD64 frame;
              RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, ctx.Rip, fn, &ctx, &handler,
                               &frame, nullptr);
            }
          }
          samples.push_back(s);
        }
        ResumeThread(target);
      }
    });
  }

  static void timeBeginPeriodish()
  {
    using Fn = UINT(WINAPI*)(UINT);
    if (auto f = reinterpret_cast<Fn>(
            GetProcAddress(LoadLibraryW(L"winmm.dll"), "timeBeginPeriod"))) {
      f(1);
    }
  }

  // writes every sample as "module+rva" frames, leaf first; resolved with the map
  // files by profile.py
  void finish(const sfs::path& out)
  {
    stop = true;
    thread.join();
    std::map<DWORD64, std::string> names;
    auto nameOf = [&](DWORD64 pc) -> const std::string& {
      auto it = names.find(pc);
      if (it != names.end()) {
        return it->second;
      }
      char mod[MAX_PATH] = "?";
      HMODULE h          = nullptr;
      std::string name   = "?";
      if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                 GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             reinterpret_cast<LPCSTR>(pc), &h)) {
        GetModuleFileNameA(h, mod, MAX_PATH);
        const char* base = strrchr(mod, 0x5c);
        char rva[32];
        std::snprintf(rva, sizeof(rva), "+%llx",
                      static_cast<unsigned long long>(
                          pc - reinterpret_cast<DWORD64>(h)));
        name = std::string(base ? base + 1 : mod) + rva;
      }
      return names.emplace(pc, name).first->second;
    };
    std::ofstream o(out, std::ios::binary);
    for (const auto& s : samples) {
      for (int i = 0; i < s.n; ++i) {
        o << nameOf(s.pc[i]) << (i + 1 < s.n ? " " : "");
      }
      o << std::endl;
    }
  }
};
#endif

int run(const sfs::path& root, int repeat, const std::string& level,
        const sfs::path& out)
{
  sfs::path data = root / L"game" / L"Data";
  std::vector<sfs::path> mods;
  if (const std::wstring real = envW(L"USVFS_BENCH_MODLIST"); !real.empty()) {
    // a real instance, read only: its Data, its mods folder and the enabled mods of a
    // profile, linked from the lowest priority up as Mod Organizer does
    data                  = envW(L"USVFS_BENCH_DATA");
    const sfs::path modsDir = envW(L"USVFS_BENCH_MODS");
    std::ifstream in{sfs::path(real)};
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') {
        line.pop_back();
      }
      if (line.size() > 1 && line[0] == '+') {
        const sfs::path mod = modsDir / sfs::u8path(line.substr(1));
        if (sfs::is_directory(mod)) {
          mods.push_back(mod);
        }
      }
    }
    std::reverse(mods.begin(), mods.end());
    sfs::create_directories(root / L"overwrite");
    std::printf("real instance: %zu mods\n", mods.size());
  } else {
    for (const auto& e : sfs::directory_iterator(root / L"mods")) {
      mods.push_back(e.path());
    }
    std::sort(mods.begin(), mods.end());
  }

  // expected listing: real Data, then every mod, then Overwrite
  // USVFS_BENCH_EXPECTED=<n> gives the count a large real instance was found to list
  // before, rather than walking every mod again
  const bool known = !envW(L"USVFS_BENCH_EXPECTED").empty();
  Expected expected;
  if (!known) {
    addTree(data, expected);
  for (const auto& m : mods) {
    addTree(m, expected);
  }
  addTree(root / L"overwrite", expected);
  }
  size_t expectedEntries = 0;
  for (const auto& [dir, names] : expected) {
    expectedEntries += names.size();
  }
  if (const std::wstring known = envW(L"USVFS_BENCH_EXPECTED"); !known.empty()) {
    expectedEntries = static_cast<size_t>(_wtoi64(known.c_str()));
  }

  usvfsParameters* params = usvfsCreateParameters();
  usvfsSetInstanceName(params, "usvfs_bench");
  usvfsSetDebugMode(params, false);
  usvfsSetLogLevel(params, parseLevel(level));
  usvfsSetCrashDumpType(params, CrashDumpsType::None);
  usvfsSetCrashDumpPath(params, "");
  usvfsInitLogging(false);
  usvfsCreateVFS(params);
  std::thread logThread(drainLog);

  const size_t memBefore = processMemory();
#if defined(_M_X64)
  char profiled[64]{};
  GetEnvironmentVariableA("USVFS_BENCH_PROFILE", profiled, sizeof(profiled));
  std::unique_ptr<Sampler> linkSampler;
  if (strcmp(profiled, "link") == 0) {
    linkSampler = std::make_unique<Sampler>();
    linkSampler->start();
  }
#endif
  const double t0        = nowMs();
  usvfsClearVirtualMappings();
  // as MO2 does: one recursive link per mod and one for overwrite
  if (GetEnvironmentVariableA("USVFS_BENCH_NO_RESERVE", nullptr, 0) == 0) {
    usvfsReserveVirtualMappings(mods.size() + 1);
  }
  const sfs::path overwrite = root / L"overwrite";
  if (GetEnvironmentVariableA("USVFS_BENCH_BATCH", nullptr, 0) != 0) {
    // the whole list in one call, as MO2 does since the batch link
    std::vector<usvfsDirectoryLink> links;
    for (const auto& m : mods) {
      links.push_back({m.c_str(), data.c_str(), LINKFLAG_RECURSIVE});
    }
    links.push_back(
        {overwrite.c_str(), data.c_str(), LINKFLAG_CREATETARGET | LINKFLAG_RECURSIVE});
    usvfsVirtualLinkDirectoriesStatic(links.data(), links.size(), nullptr, nullptr,
                                      nullptr);
  } else {
    for (const auto& m : mods) {
      usvfsVirtualLinkDirectoryStatic(m.c_str(), data.c_str(), LINKFLAG_RECURSIVE);
    }
    usvfsVirtualLinkDirectoryStatic(overwrite.c_str(), data.c_str(),
                                    LINKFLAG_CREATETARGET | LINKFLAG_RECURSIVE);
  }
  const double linkMs    = nowMs() - t0;
#if defined(_M_X64)
  if (linkSampler) {
    linkSampler->finish(out.wstring() + L".link.profile.txt");
  }
#endif
  const size_t memAfter  = processMemory();

  wchar_t self[MAX_PATH];
  GetModuleFileNameW(nullptr, self, MAX_PATH);
  const sfs::path childOut = out.wstring() + L".child";
  std::wstring command    = L"\"" + std::wstring(self) + L"\" child \"" +
                         root.wstring() + L"\" " + std::to_wstring(repeat) + L" \"" +
                         childOut.wstring() + L"\" " + std::to_wstring(expectedEntries);
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  const double tSpawn = nowMs();
  if (!usvfsCreateProcessHooked(nullptr, command.data(), nullptr, nullptr, FALSE, 0,
                                nullptr, data.c_str(), &si, &pi)) {
    std::printf("usvfsCreateProcessHooked failed: %lu\n", GetLastError());
    return 2;
  }
  WaitForSingleObject(pi.hProcess, INFINITE);
  const double tEnd = nowMs();
  DWORD exitCode    = 99;
  GetExitCodeProcess(pi.hProcess, &exitCode);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);

  Sleep(200);
  g_stopLog = true;
  logThread.join();
  usvfsDisconnectVFS();
  usvfsFreeParameters(params);

  std::string childJson;
  {
    std::ifstream in(childOut, std::ios::binary);
    childJson.assign(std::istreambuf_iterator<char>(in), {});
  }
  std::ofstream o(out, std::ios::binary);
  char head[1024];
  std::snprintf(head, sizeof(head),
                "{\"mods\":%zu,\"expectedEntries\":%zu,\"linkMs\":%.1f,"
                "\"linkPrivateMB\":%.1f,\"spawnToExitMs\":%.1f,\"spawnStartMs\":%.3f,"
                "\"exitCode\":%lu,\"logLines\":%lld,\"logWarnings\":%d,"
                "\"logErrors\":%d,\"treeGrowths\":%d,\"child\":",
                mods.size(), expectedEntries, linkMs,
                (static_cast<double>(memAfter) - static_cast<double>(memBefore)) /
                    1048576.0,
                tEnd - tSpawn, tSpawn, exitCode, g_logLines.load(), g_logWarnings.load(),
                g_logErrors.load(), g_treeGrowths.load());
  o << head << (childJson.empty() ? "null" : childJson) << "}\n";
  std::printf("%s%s}\n", head, childJson.c_str());
  return exitCode == 0 ? 0 : 3;
}

// ---- child ----

struct Listing
{
  size_t entries = 0;
  std::vector<std::wstring> files;
  std::vector<std::wstring> dirs;
};

void scanFind(const std::wstring& dir, bool largeFetch, bool collect, Listing& out)
{
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd,
                              FindExSearchNameMatch, nullptr,
                              largeFetch ? FIND_FIRST_EX_LARGE_FETCH : 0);
  if (h == INVALID_HANDLE_VALUE) {
    return;
  }
  std::vector<std::wstring> subdirs;
  do {
    if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) {
      continue;
    }
    ++out.entries;
    const std::wstring p = dir + L"\\" + fd.cFileName;
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
      subdirs.push_back(p);
      if (collect) {
        out.dirs.push_back(p);
      }
    } else if (collect) {
      out.files.push_back(p);
    }
  } while (FindNextFileW(h, &fd));
  FindClose(h);
  for (const auto& s : subdirs) {
    scanFind(s, largeFetch, collect, out);
  }
}


struct Phase
{
  std::string name;
  std::vector<double> ms;
  size_t count = 0;
};

int child(const sfs::path& root, int repeat, const sfs::path& out, size_t expected)
{
  const double start = nowMs();
  std::wstring data = (root / L"game" / L"Data").wstring();
  if (const std::wstring real = envW(L"USVFS_BENCH_DATA"); !real.empty()) {
    data = real;
  }
  std::vector<Phase> phases;
  bool ok = true;

  Listing first;
  const double firstScanStart = nowMs();
  scanFind(data, true, true, first);
  const double firstScanMs = nowMs() - firstScanStart;
  std::printf("child: first scan %zu entries, %zu files, %zu dirs, %.1f ms\n",
              first.entries, first.files.size(), first.dirs.size(), firstScanMs);
  std::fflush(stdout);
  if (first.entries != expected) {
    std::printf("child: listed %zu entries, expected %zu\n", first.entries, expected);
    ok = false;
  }

  char profiled[64]{};
  GetEnvironmentVariableA("USVFS_BENCH_PROFILE", profiled, sizeof(profiled));
  // USVFS_BENCH_PHASES=a,b,... runs only those phases
  char only[256]{};
  GetEnvironmentVariableA("USVFS_BENCH_PHASES", only, sizeof(only));
  auto timed = [&](const char* name, auto&& body) {
    if (only[0] != 0 &&
        (std::string(",") + only + ",").find(std::string(",") + name + ",") ==
            std::string::npos) {
      return;
    }
    Phase p{name};
#if defined(_M_X64)
    std::unique_ptr<Sampler> sampler;
    if (strcmp(profiled, name) == 0) {
      sampler = std::make_unique<Sampler>();
      sampler->start();
    }
#endif
    for (int r = 0; r < repeat; ++r) {
      const double t = nowMs();
      p.count        = body();
      p.ms.push_back(nowMs() - t);
    }
#if defined(_M_X64)
    if (sampler) {
      sampler->finish(out.wstring() + L".profile.txt");
    }
#endif
    std::printf("child: %s done, %zu, first %.1f ms\n", name, p.count, p.ms.front());
    std::fflush(stdout);
    phases.push_back(p);
  };

  timed("scanLargeFetch", [&] {
    Listing l;
    scanFind(data, true, false, l);
    return l.entries;
  });
  timed("scanSmall", [&] {
    Listing l;
    scanFind(data, false, false, l);
    return l.entries;
  });
  timed("patternPerDir", [&] {
    size_t n = 0;
    for (const auto& d : first.dirs) {
      WIN32_FIND_DATAW fd;
      HANDLE h = FindFirstFileExW((d + L"\\*.nif").c_str(), FindExInfoBasic, &fd,
                                  FindExSearchNameMatch, nullptr, 0);
      if (h != INVALID_HANDLE_VALUE) {
        do {
          ++n;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
      }
    }
    return n;
  });
  // what a Bethesda game asks of Data at start: plugins, archives, ini files and the
  // script extender's plugins, each by pattern
  timed("rootPatterns", [&] {
    size_t n = 0;
    for (const wchar_t* pattern : {L"\\*.esp", L"\\*.esm", L"\\*.esl", L"\\*.bsa",
                                   L"\\*.ini", L"\\SKSE\\Plugins\\*.dll"}) {
      WIN32_FIND_DATAW fd;
      HANDLE h = FindFirstFileExW((data + pattern).c_str(), FindExInfoBasic, &fd,
                                  FindExSearchNameMatch, nullptr, 0);
      if (h != INVALID_HANDLE_VALUE) {
        do {
          ++n;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
      }
    }
    return n;
  });
  timed("getAttributes", [&] {
    size_t n = 0;
    for (const auto& f : first.files) {
      n += GetFileAttributesW(f.c_str()) != INVALID_FILE_ATTRIBUTES;
    }
    return n;
  });
  timed("getAttributesMissing", [&] {
    size_t n = 0;
    for (const auto& f : first.files) {
      n += GetFileAttributesW((f + L".missing").c_str()) == INVALID_FILE_ATTRIBUTES;
    }
    return n;
  });
  // one file in 16, for lists too large to open every file of
  timed("openReadSample", [&] {
    size_t n = 0;
    char b[16];
    for (size_t i = 0; i < first.files.size(); i += 16) {
      HANDLE h = CreateFileW(first.files[i].c_str(), GENERIC_READ, FILE_SHARE_READ,
                             nullptr, OPEN_EXISTING, 0, nullptr);
      if (h != INVALID_HANDLE_VALUE) {
        DWORD read = 0;
        n += ReadFile(h, b, sizeof(b), &read, nullptr) && read > 0;
        CloseHandle(h);
      }
    }
    return n;
  });
  timed("openRead", [&] {
    size_t n = 0;
    char b[16];
    for (const auto& f : first.files) {
      HANDLE h = CreateFileW(f.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                             OPEN_EXISTING, 0, nullptr);
      if (h != INVALID_HANDLE_VALUE) {
        DWORD read = 0;
        n += ReadFile(h, b, sizeof(b), &read, nullptr) && read > 0;
        CloseHandle(h);
      }
    }
    return n;
  });

  // the same work spread over USVFS_BENCH_THREADS threads (4 by default), as a game
  // or a plugin loading on several threads at once; compared with the one-thread
  // phase it shows how much the hooks hold the threads up
  const size_t threads = [] {
    const std::wstring t = envW(L"USVFS_BENCH_THREADS");
    const size_t n = t.empty() ? 4 : std::wcstoul(t.c_str(), nullptr, 10);
    return n == 0 ? size_t{1} : n;
  }();
  auto onThreads = [&](size_t items, auto&& work) {
    std::atomic<size_t> total{0};
    std::vector<std::thread> pool;
    for (size_t t = 0; t < threads; ++t) {
      pool.emplace_back([&, t] {
        size_t n = 0;
        for (size_t i = t; i < items; i += threads) {
          n += work(i);
        }
        total += n;
      });
    }
    for (auto& th : pool) {
      th.join();
    }
    return total.load();
  };
  timed("getAttributesMT", [&] {
    return onThreads(first.files.size(), [&](size_t i) -> size_t {
      return GetFileAttributesW(first.files[i].c_str()) != INVALID_FILE_ATTRIBUTES;
    });
  });
  timed("patternPerDirMT", [&] {
    return onThreads(first.dirs.size(), [&](size_t i) -> size_t {
      size_t n = 0;
      WIN32_FIND_DATAW fd;
      HANDLE h = FindFirstFileExW((first.dirs[i] + L"\\*.nif").c_str(), FindExInfoBasic,
                                  &fd, FindExSearchNameMatch, nullptr, 0);
      if (h != INVALID_HANDLE_VALUE) {
        do {
          ++n;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
      }
      return n;
    });
  });
  timed("openReadSampleMT", [&] {
    return onThreads((first.files.size() + 15) / 16, [&](size_t i) -> size_t {
      char b[16];
      HANDLE h = CreateFileW(first.files[i * 16].c_str(), GENERIC_READ, FILE_SHARE_READ,
                             nullptr, OPEN_EXISTING, 0, nullptr);
      if (h == INVALID_HANDLE_VALUE) {
        return 0;
      }
      DWORD read = 0;
      const bool got = ReadFile(h, b, sizeof(b), &read, nullptr) && read > 0;
      CloseHandle(h);
      return got ? 1 : 0;
    });
  });

  for (const auto& p : phases) {
    if (p.name == "getAttributes" || p.name == "getAttributesMT" || p.name == "openRead" ||
        p.name == "getAttributesMissing") {
      if (p.count != first.files.size()) {
        std::printf("child: %s got %zu of %zu files\n", p.name.c_str(), p.count,
                    first.files.size());
        ok = false;
      }
    } else if (p.name == "openReadSample" || p.name == "openReadSampleMT") {
      // empty files read nothing: only the count of a whole list is checked
    } else if (p.name != "patternPerDir" && p.name != "patternPerDirMT" &&
               p.name != "rootPatterns" &&
               p.count != expected) {
      std::printf("child: %s listed %zu, expected %zu\n", p.name.c_str(), p.count,
                  expected);
      ok = false;
    }
  }

  std::ofstream o(out, std::ios::binary);
  char buf[256];
  std::snprintf(buf, sizeof(buf),
                "{\"startMs\":%.3f,\"entries\":%zu,\"files\":%zu,\"dirs\":%zu,"
                "\"firstScanMs\":%.1f,\"ok\":%s,\"phases\":{",
                start, first.entries, first.files.size(), first.dirs.size(), firstScanMs,
                ok ? "true" : "false");
  o << buf;
  bool firstPhase = true;
  for (auto& p : phases) {
    std::sort(p.ms.begin(), p.ms.end());
    std::snprintf(buf, sizeof(buf), "%s\"%s\":{\"min\":%.1f,\"median\":%.1f,\"n\":%zu}",
                  firstPhase ? "" : ",", p.name.c_str(), p.ms.front(),
                  p.ms[p.ms.size() / 2], p.count);
    o << buf;
    firstPhase = false;
  }
  o << "}}";
  return ok ? 0 : 1;
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
  if (argc >= 7 && std::wstring(argv[1]) == L"gen") {
    return gen(argv[2], _wtoi(argv[3]), _wtoi(argv[4]), _wtoi(argv[5]), _wtoi(argv[6]));
  }
  if (argc >= 6 && std::wstring(argv[1]) == L"run") {
    const std::wstring lv(argv[4]);
    return run(argv[2], _wtoi(argv[3]), std::string(lv.begin(), lv.end()), argv[5]);
  }
  if (argc >= 6 && std::wstring(argv[1]) == L"child") {
    return child(argv[2], _wtoi(argv[3]), argv[4], _wtoi64(argv[5]));
  }
  std::printf("usage: see the top of main.cpp\n");
  return 64;
}
