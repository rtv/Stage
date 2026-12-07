// Mutation fuzzer for the world file parser, Stg::Worldfile::Load(std::istream&).
//
// Not built by default. Build it against a sanitizer build of libstage:
//
//   cmake -DCMAKE_BUILD_TYPE=debug \
//         -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
//         -DCMAKE_C_FLAGS="-fsanitize=address,undefined" \
//         -DCMAKE_SHARED_LINKER_FLAGS="-fsanitize=address,undefined" \
//         -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined" <src>
//   make worldfile_fuzz
//
// Run it from worlds/ (so includes resolve) with seed world files:
//
//   cd worlds && mkdir -p /tmp/wffuzz && \
//     <build>/tests/worldfile_fuzz 300 /tmp/wffuzz ../tests/worldfile/*.world *.world *.inc
//
// Each input runs in a forked child, so crashes, sanitizer reports and hangs
// (>5 s) are recorded and fuzzing continues. Failing inputs are saved as
// <outdir>/crash-N.world with the child's stderr in crash-N.log. No
// coverage guidance (Apple's clang has no libFuzzer), so mutations are
// biased towards parser-relevant tokens instead.
//
#include "worldfile.hh"
#include <chrono>
#include <cstdio>
#include <fcntl.h>
#include <fstream>
#include <random>
#include <signal.h>
#include <sstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

static const char *dict[] = {"(", ")", "[", "]", "\"", "define ", "include ", "\n", " ", "#",
  "0", "-1", "1e308", "nan", "\"\"", "name ", "pose ", "size ", "x", "[ ]", "( )", "define a a ",
  "define b position ", "b ( )", "a ( )", "include \"", "\"/dev/zero\"", "999999999999999999999",
  "unit_length \"cm\"", "unit_angle \"radians\"", "test 1", "\t", "\r", "\\", "%s%s%n"};

static std::string mutate(std::string s, std::mt19937 &rng)
{
  int n = 1 + rng() % 6;
  for (int k = 0; k < n; ++k) {
    size_t len = s.size();
    size_t pos = len ? rng() % (len + 1) : 0;
    switch (rng() % 7) {
    case 0: if (len) s[rng() % len] = (char)(rng() % 256); break;               // random byte
    case 1: s.insert(pos, dict[rng() % (sizeof dict / sizeof *dict)]); break;    // dictionary token
    case 2: if (len) s.erase(pos, std::min<size_t>(1 + rng() % 16, len - std::min(pos, len))); break;
    case 3: if (len) { size_t a = rng() % len, l = 1 + rng() % 64; s.insert(pos, s.substr(a, l)); } break;
    case 4: if (len) s.erase(pos, 1); break;
    case 5: if (len > 2) { size_t a = rng() % len; s.resize(a); } break;        // truncate
    case 6: { std::string d = dict[rng() % (sizeof dict / sizeof *dict)]; s.insert(pos, d + d + d); } break;
    }
  }
  return s;
}

static int run_one(const std::string &input)
{
  Stg::Worldfile wf;
  std::istringstream in(input);
  if (wf.Load(in, "fuzz.world")) {
    // exercise the read accessors on every entity
    for (int e = 0; e < wf.GetEntityCount(); ++e) {
      (void)wf.GetEntityType(e);
      (void)wf.GetEntityParent(e);
      (void)wf.ReadString(e, "name", "");
      (void)wf.ReadFloat(e, "pose", 0);
      (void)wf.ReadInt(e, "port", 0);
      (void)wf.ReadLength(e, "size", 0);
      (void)wf.ReadAngle(e, "pose", 0);
    }
    wf.WarnUnused();
  }
  return 0;
}

int main(int argc, char **argv)
{
  double seconds = atof(argv[1]);
  std::string outdir = argv[2];
  std::vector<std::string> seeds;
  for (int i = 3; i < argc; ++i) {
    std::ifstream f(argv[i]); std::stringstream ss; ss << f.rdbuf(); seeds.push_back(ss.str());
  }
  std::mt19937 rng(12345);
  auto t0 = std::chrono::steady_clock::now();
  long runs = 0, crashes = 0, hangs = 0;
  std::string logpath = outdir + "/child.log";
  while (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < seconds) {
    std::string input = mutate(seeds[rng() % seeds.size()], rng);
    pid_t pid = fork();
    if (pid == 0) {
      int fd = open(logpath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
      dup2(fd, 2); int nul = open("/dev/null", O_WRONLY); dup2(nul, 1);
      alarm(5);
      run_one(input);
      _exit(0);
    }
    int st; waitpid(pid, &st, 0); ++runs;
    bool bad = !(WIFEXITED(st) && WEXITSTATUS(st) == 0);
    bool hang = WIFSIGNALED(st) && WTERMSIG(st) == SIGALRM;
    if (bad && (crashes + hangs) < 300) {
      long id = crashes + hangs;
      std::ofstream(outdir + "/crash-" + std::to_string(id) + ".world") << input;
      std::ifstream l(logpath); std::ofstream o(outdir + "/crash-" + std::to_string(id) + ".log");
      o << (hang ? "HANG\n" : "") << "status " << st << "\n" << l.rdbuf();
    }
    if (bad) (hang ? hangs : crashes)++;
  }
  printf("runs=%ld failing=%ld hangs=%ld\n", runs, crashes, hangs);
}
