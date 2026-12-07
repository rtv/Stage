// Unit tests for Stg::Model. usage: model_unit <test name>  (one CTest each)
#include "stage.hh"
#include <cstdio>
#include <cstring>
#include <map>
#include <new>
#include <string>

static int failures = 0;
#define CHECK(cond)                                                                                \
  do {                                                                                             \
    if (!(cond)) {                                                                                 \
      fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);                     \
      ++failures;                                                                                  \
    }                                                                                              \
  } while (0)

// The pose-only "dummy" Model() (used by ModelFiducial::Update to search the
// fiducial sets) must report the pose it was given. Its global-pose cache
// flag was left uninitialised, so whatever was in memory decided whether
// GetGlobalPose() returned the pose or garbage: fiducial sensors on some
// runs saw no neighbours, making seeded multi-threaded runs differ.
// Construct it over zeroed memory (which reads as "cache valid") to make
// the old behaviour fail every time.
// A dummy model with the members ModelFiducial uses (it is a friend) made public
struct DummyModel : Stg::Model {
  using Stg::Model::InvalidateGlobalPose;
  using Stg::Model::pose;
};

static void test_dummy_model_global_pose()
{
  alignas(DummyModel) static unsigned char memory[sizeof(DummyModel)];
  memset(memory, 0, sizeof memory);
  DummyModel *edge = new (memory) DummyModel();

  edge->pose = Stg::Pose(5, 6, 0, 0);
  const Stg::Pose a = edge->GetGlobalPose();
  CHECK(a.x == 5 && a.y == 6);

  // Changing the pose directly then invalidating gives the new pose, also
  // on the main thread, which caches it.
  edge->pose = Stg::Pose(7, 8, 0, 0);
  edge->InvalidateGlobalPose();
  const Stg::Pose b = edge->GetGlobalPose();
  CHECK(b.x == 7 && b.y == 8);

  edge->~DummyModel();
}

int main(int argc, char **argv)
{
  const std::map<std::string, void (*)()> tests = {
    { "dummy_model_global_pose", test_dummy_model_global_pose },
  };
  if (argc != 2 || !tests.count(argv[1])) {
    fprintf(stderr, "usage: %s <test>\n", argv[0]);
    return 2;
  }
  tests.at(argv[1])();
  printf("%s %s\n", failures ? "FAIL" : "PASS", argv[1]);
  return failures ? 1 : 0;
}
