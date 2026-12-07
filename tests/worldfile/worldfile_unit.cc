// Unit tests for Stg::Worldfile that need a running process rather than a
// world file. usage: worldfile_unit <test name>   (one CTest per test)
#include "worldfile.hh"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sstream>
#include <string>

using Stg::Worldfile;

static int failures = 0;
#define CHECK(cond)                                                                                \
  do {                                                                                             \
    if (!(cond)) {                                                                                 \
      fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);                     \
      ++failures;                                                                                  \
    }                                                                                              \
  } while (0)

// Load a world file from a string.
static bool load(Worldfile &wf, const std::string &text, const char *name = "unit.world")
{
  std::istringstream in(text);
  return wf.Load(in, name);
}

// Looking a file up in STAGEPATH must not modify STAGEPATH.
static void test_stagepath_unchanged()
{
  const char *path = "/nonexistent-stage-dir-a:/nonexistent-stage-dir-b";
  setenv("STAGEPATH", path, 1);
  Worldfile wf;
  CHECK(!wf.Load(std::string("no-such-file.world"))); // searches STAGEPATH
  const char *after = getenv("STAGEPATH");
  CHECK(after != NULL && strcmp(after, path) == 0);
  if (after)
    fprintf(stderr, "STAGEPATH after lookup: \"%s\"\n", after);
}

int main(int argc, char **argv)
{
  const std::map<std::string, void (*)()> tests = {
    { "stagepath_unchanged", test_stagepath_unchanged },
  };
  if (argc != 2 || !tests.count(argv[1])) {
    fprintf(stderr, "usage: %s <test>; tests:", argv[0]);
    for (auto &t : tests)
      fprintf(stderr, " %s", t.first.c_str());
    fprintf(stderr, "\n");
    return 2;
  }
  tests.at(argv[1])();
  printf("%s %s\n", failures ? "FAIL" : "PASS", argv[1]);
  return failures ? 1 : 0;
}
