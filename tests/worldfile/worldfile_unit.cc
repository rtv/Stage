// Unit tests for Stg::Worldfile that need a running process rather than a
// world file. usage: worldfile_unit <test name>   (one CTest per test)
#include "worldfile.hh"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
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

// A tuple with too few values is an error in the world file: report it and
// leave the outputs alone, but don't exit() the host program.
static void test_tuple_too_short()
{
  Worldfile wf;
  CHECK(load(wf, "pose [ 1 2 ]\n"));
  double x = -1, y = -1, z = -1, a = -1;
  CHECK(wf.ReadTuple(0, "pose", 0, 4, "llla", &x, &y, &z, &a) == 0); // used to exit(-1)
  CHECK(x == -1 && y == -1 && z == -1 && a == -1);
  CHECK(wf.ReadErrorCount() == 1);

  // a long enough tuple still reads fine, and is not an error
  double p = 0, q = 0;
  CHECK(wf.ReadTuple(0, "pose", 0, 2, "ff", &p, &q) == 2);
  CHECK(p == 1 && q == 2);
  CHECK(wf.ReadErrorCount() == 1);
}

// A value that isn't a number at all is an error (it used to read as 0:
// "resolution "abc"" made stage divide by zero and hang). A number with
// junk after it still reads as the number, with a warning.
static void test_non_numeric_values()
{
  Worldfile wf;
  CHECK(load(wf, "resolution \"abc\"\nempty \"\"\nspeed \"0.5m\"\ncount 7\n"
                 "pose [ 1 \"x\" 3 ]\n"));
  CHECK(wf.ReadFloat(0, "resolution", 0.02) == 0.02); // default, not 0
  CHECK(wf.ReadErrorCount() == 1);
  CHECK(wf.ReadInt(0, "empty", 5) == 5);
  CHECK(wf.ReadErrorCount() == 2);
  CHECK(wf.ReadFloat(0, "speed", 0) == 0.5); // leading number, warning only
  CHECK(wf.ReadErrorCount() == 2);
  CHECK(wf.ReadInt(0, "count", 0) == 7);
  double a = -1, b = -1, c = -1;
  wf.ReadTuple(0, "pose", 0, 3, "fff", &a, &b, &c);
  CHECK(a == 1 && b == -1 && c == 3); // the bad value is left unchanged
  CHECK(wf.ReadErrorCount() == 3);
}

// A property given an empty tuple has no value; reading it as a single
// value used to index an empty vector (undefined behaviour; found by the
// fuzzer). It is an error, and the read returns the default.
static void test_empty_value()
{
  Worldfile wf;
  CHECK(load(wf, "speed [ ]\nname [ ]\nmap [ ]\n"));
  CHECK(wf.ReadFloat(0, "speed", 7) == 7);
  CHECK(wf.ReadErrorCount() == 1);
  CHECK(wf.ReadString(0, "name", "dflt") == "dflt");
  CHECK(wf.ReadErrorCount() == 2);
  CHECK(strcmp(wf.ReadFilename(0, "map", "none"), "none") == 0);
  CHECK(wf.ReadErrorCount() == 3);
}

// Saving a loaded world file writes it back unchanged (Save() rewrites the
// token stream, so the tokenizer must keep spaces, comments and newlines).
// Run from the source tree's worlds/ directory.
static void test_save_round_trip()
{
  const char *files[] = { "simple.world", "fasr.world", "pioneer.inc", "sick.inc",
                          "benchmark/hospital.world", "everything.world" };
  for (const char *file : files) {
    std::ifstream in(file);
    std::stringstream original;
    original << in.rdbuf();
    CHECK(!original.str().empty());

    Worldfile wf;
    std::istringstream text(original.str());
    CHECK(wf.Load(text, file));
    const std::string saved_path = std::string(getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp")
        + "/stage-roundtrip.world";
    CHECK(wf.Save(saved_path));
    std::ifstream back(saved_path);
    std::stringstream saved;
    saved << back.rdbuf();
    if (saved.str() != original.str())
      fprintf(stderr, "%s: saved file differs from the original\n", file);
    CHECK(saved.str() == original.str());
    remove(saved_path.c_str());
  }
}

int main(int argc, char **argv)
{
  const std::map<std::string, void (*)()> tests = {
    { "stagepath_unchanged", test_stagepath_unchanged },
    { "property_lookup_per_file", test_property_lookup_per_file },
    { "tuple_too_short", test_tuple_too_short },
    { "non_numeric_values", test_non_numeric_values },
    { "empty_value", test_empty_value },
    { "save_round_trip", test_save_round_trip },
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
