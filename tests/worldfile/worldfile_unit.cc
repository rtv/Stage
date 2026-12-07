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

// Two world files open at once (e.g. "stage a.world b.world", or a reload)
// must each return their own values for the same property.
static void test_property_lookup_per_file()
{
  // Different layouts, so a property found in the wrong file points at the
  // wrong token, and properties that exist in only one file.
  Worldfile a, b;
  CHECK(load(a, "speed 1\nwidth 5\n"));
  CHECK(load(b, "# a comment first\n\nspeed 2\n"));
  CHECK(a.ReadInt(0, "speed", -1) == 1);
  CHECK(b.ReadInt(0, "speed", -1) == 2);
  CHECK(a.ReadInt(0, "width", -1) == 5);
  CHECK(b.ReadInt(0, "width", -1) == -1); // b has no width
  CHECK(a.ReadInt(0, "speed", -1) == 1);

  // and a lookup must not return a property from a file that is gone
  {
    Worldfile c;
    CHECK(load(c, "depth 3\n"));
    CHECK(c.ReadInt(0, "depth", -1) == 3);
  }
  Worldfile d;
  CHECK(load(d, "\n"));
  CHECK(d.ReadInt(0, "depth", -1) == -1); // not defined in d
}

int main(int argc, char **argv)
{
  const std::map<std::string, void (*)()> tests = {
    { "stagepath_unchanged", test_stagepath_unchanged },
    { "property_lookup_per_file", test_property_lookup_per_file },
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
