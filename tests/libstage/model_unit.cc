// Unit tests for Stg::Model. usage: model_unit <test name>  (one CTest each)
#include "stage.hh"
#include <algorithm>
#include <cmath>
#include <sstream>
#include <cstdio>
#include <cstring>
#include <map>
#include <new>
#include <string>
#include <vector>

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

// Callbacks recorded by the callback tests: (which function, its arg)
static std::vector<std::pair<char, int> > calls;
static int cb_a(Stg::Model *, void *arg) { calls.push_back({ 'a', arg ? *(int *)arg : 0 }); return 0; }
static int cb_b(Stg::Model *, void *arg) { calls.push_back({ 'b', arg ? *(int *)arg : 0 }); return 0; }
static int cb_once(Stg::Model *, void *) { calls.push_back({ 'o', 0 }); return 1; } // cancel me
static int cb_remove_b(Stg::Model *mod, void *)
{
  calls.push_back({ 'r', 0 });
  mod->RemoveCallback(Stg::Model::CB_UPDATE, (Stg::model_callback_t)cb_b);
  return 0;
}

static Stg::World *test_world()
{
  static Stg::World *world = NULL;
  if (!world) {
    int argc = 1;
    char arg0[] = "model_unit", *args[] = { arg0, NULL }, **argv = args;
    Stg::Init(&argc, &argv);
    world = new Stg::World("test");
  }
  return world;
}

// Callbacks run in the order they were added. They were kept in a std::set
// ordered by function address, so the order depended on where the code was
// loaded (e.g. whether a noise callback ran before or after the Player
// plugin's publish callback).
static void test_callback_order()
{
  Stg::Model mod(test_world(), NULL, "model", "order");
  // add the function with the higher address first, so address order and
  // insertion order disagree
  const bool a_higher = (uintptr_t)cb_a > (uintptr_t)cb_b;
  Stg::model_callback_t first = (Stg::model_callback_t)(a_higher ? cb_a : cb_b);
  Stg::model_callback_t second = (Stg::model_callback_t)(a_higher ? cb_b : cb_a);
  mod.AddCallback(Stg::Model::CB_UPDATE, first, NULL);
  mod.AddCallback(Stg::Model::CB_UPDATE, second, NULL);
  calls.clear();
  mod.CallCallbacks(Stg::Model::CB_UPDATE);
  CHECK(calls.size() == 2);
  if (calls.size() == 2)
    CHECK(calls[0].first == (a_higher ? 'a' : 'b') && calls[1].first == (a_higher ? 'b' : 'a'));
}

// RemoveCallback removes a callback whatever argument it was added with.
// It only matched callbacks added with a NULL argument.
static void test_remove_callback_with_arg()
{
  Stg::Model mod(test_world(), NULL, "model", "remove");
  int x = 1, y = 2;
  mod.AddCallback(Stg::Model::CB_UPDATE, (Stg::model_callback_t)cb_a, &x);
  mod.AddCallback(Stg::Model::CB_UPDATE, (Stg::model_callback_t)cb_a, &y);
  mod.AddCallback(Stg::Model::CB_UPDATE, (Stg::model_callback_t)cb_b, &x);
  CHECK(mod.RemoveCallback(Stg::Model::CB_UPDATE, (Stg::model_callback_t)cb_a) == 1);
  calls.clear();
  mod.CallCallbacks(Stg::Model::CB_UPDATE);
  CHECK(calls.size() == 1 && calls[0].first == 'b');
}

// Adding the same function and argument twice registers it once (as the set
// did); a callback returning true is cancelled; a callback may remove
// another callback while callbacks are being called.
static void test_callback_add_remove_while_calling()
{
  Stg::Model mod(test_world(), NULL, "model", "while");
  int x = 1;
  mod.AddCallback(Stg::Model::CB_UPDATE, (Stg::model_callback_t)cb_a, &x);
  mod.AddCallback(Stg::Model::CB_UPDATE, (Stg::model_callback_t)cb_a, &x); // duplicate
  mod.AddCallback(Stg::Model::CB_UPDATE, (Stg::model_callback_t)cb_once, NULL);
  mod.AddCallback(Stg::Model::CB_UPDATE, (Stg::model_callback_t)cb_remove_b, NULL);
  mod.AddCallback(Stg::Model::CB_UPDATE, (Stg::model_callback_t)cb_b, NULL);

  calls.clear();
  const int remaining = mod.CallCallbacks(Stg::Model::CB_UPDATE);
  // a, once, remove_b; b was removed before its turn
  CHECK(calls.size() == 3);
  CHECK(remaining == 2); // a and remove_b

  calls.clear();
  mod.CallCallbacks(Stg::Model::CB_UPDATE);
  CHECK(calls.size() == 2); // a and remove_b; once was cancelled
}

static bool contains(std::vector<Stg::Model *> &v, Stg::Model *m)
{
  return std::find(v.begin(), v.end(), m) != v.end();
}

// A model released by its parent (e.g. dropped by a gripper) becomes a
// top-level model again: it must be back in the world's children, which
// the world deletes, saves and reloads. SetParent(NULL) only re-registered
// it with World::AddModel, so it was lost from world->children.
static void test_set_parent_null()
{
  Stg::World *world = test_world();
  Stg::Model *holder = new Stg::Model(world, NULL, "model", "holder");
  Stg::Model *puck = new Stg::Model(world, NULL, "model", "puck");
  CHECK(contains(world->GetChildren(), puck));

  puck->SetParent(holder); // picked up
  CHECK(!contains(world->GetChildren(), puck));
  CHECK(contains(holder->GetChildren(), puck));

  puck->SetParent(NULL); // dropped
  CHECK(contains(world->GetChildren(), puck));
  CHECK(!contains(holder->GetChildren(), puck));
}

// Energy used per step is power x the step's duration. It used a fixed
// 100 ms, so with "interval_sim 20" (as fasr.world has) robots drained and
// charged 5 times too fast.
static void test_energy_uses_sim_interval()
{
  test_world(); // runs Stg::Init()
  // Never deleted: destroying a World's models without a GUI makes OpenGL
  // calls (a separate, known problem).
  Stg::World &world = *new Stg::World("energy");
  std::istringstream text("interval_sim 10\nquit_time 0\n"
                          "model( name \"m\" watts 100 kjoules 1 kjoules_capacity 1 )\n");
  CHECK(world.Load(text, "energy.world"));
  Stg::Model *m = world.GetModel("m");
  CHECK(m != NULL);
  if (!m)
    return;
  m->Subscribe(); // energy is only accounted for while a model is in use
  Stg::PowerPack *pp = m->FindPowerPack();
  CHECK(pp != NULL);
  if (!pp)
    return;
  const double before = pp->GetStored();
  for (int i = 0; i < 10; i++) // 10 steps of 10 ms
    world.Update();
  const double used = before - pp->GetStored();
  fprintf(stderr, "used %.3f J (expected 10 J: 100 W for 0.1 s)\n", used);
  CHECK(fabs(used - 10.0) < 1e-6);
}

// A headless world from world-file text, with one subscribed position
// model named "r". Never deleted (see test_energy_uses_sim_interval).
static Stg::ModelPosition *position_world(const std::string &model)
{
  test_world(); // runs Stg::Init()
  Stg::World &world = *new Stg::World("position");
  std::istringstream text("interval_sim 100\nquit_time 0\n" + model + "\n");
  if (!world.Load(text, "position.world"))
    return NULL;
  Stg::ModelPosition *r = dynamic_cast<Stg::ModelPosition *>(world.GetModel("r"));
  if (r)
    r->Subscribe();
  return r;
}

static void step(Stg::ModelPosition *r, int n)
{
  for (int i = 0; i < n; i++)
    r->GetWorld()->Update();
}

// Odometry of a sideways (omni) motion: 0.5 m/s to the robot's left for
// 1 s is +0.5 m in y. The y term had the wrong sign in both axes.
static void test_odometry_sideways()
{
  Stg::ModelPosition *r = position_world(
      "position( name \"r\" drive \"omni\" localization \"odom\" odom_error [ 0 0 0 0 ] )");
  CHECK(r != NULL);
  if (!r)
    return;
  r->SetSpeed(0, 0.5, 0);
  step(r, 10);
  const Stg::Pose truth = r->GetGlobalPose();
  fprintf(stderr, "true y %.3f, odometry y %.3f\n", truth.y, r->est_pose.y);
  // (the true pose lags the estimate by one step: 9 of the 10 steps moved)
  CHECK(fabs(truth.y - 0.5) < 0.06);
  CHECK(fabs(r->est_pose.y - 0.5) < 1e-6);
  CHECK(fabs(r->est_pose.x) < 1e-6);
}

// Omni position control drives towards the goal whatever the heading: the
// goal error is in the world frame and must be turned into the robot's
// frame. Facing +y, going to (1, 0) went the wrong way.
static void test_omni_goto_any_heading()
{
  Stg::ModelPosition *r = position_world(
      "position( name \"r\" drive \"omni\" localization \"gps\" pose [ 0 0 0 90 ] )");
  CHECK(r != NULL);
  if (!r)
    return;
  r->GoTo(1, 0, M_PI / 2);
  step(r, 60); // 6 s: plenty at 0.4 m/s
  const Stg::Pose p = r->GetGlobalPose();
  fprintf(stderr, "omni goto (1, 0) facing +y: reached (%.3f, %.3f)\n", p.x, p.y);
  CHECK(fabs(p.x - 1) < 0.05 && fabs(p.y) < 0.05);
}

// Position control limits its speeds. The differential drive's turn rate
// had no upper limit (a min() was overwritten by the max() after it), and
// the omni drive had no lower limit.
static void test_goto_speed_limits()
{
  Stg::ModelPosition *d = position_world(
      "position( name \"r\" drive \"diff\" localization \"gps\" )");
  CHECK(d != NULL);
  if (d) {
    d->GoTo(0, 0, Stg::dtor(170)); // turn on the spot
    step(d, 2);
    fprintf(stderr, "diff turn rate %.3f (limit 1)\n", d->GetVelocity().a);
    CHECK(fabs(d->GetVelocity().a) <= 1.0 + 1e-9);
  }
  Stg::ModelPosition *o = position_world(
      "position( name \"r\" drive \"omni\" localization \"gps\" )");
  CHECK(o != NULL);
  if (o) {
    o->GoTo(-5, -5, Stg::dtor(-170));
    step(o, 2);
    const Stg::Velocity v = o->GetVelocity();
    fprintf(stderr, "omni speeds %.3f %.3f %.3f (limits 0.4 0.4 1)\n", v.x, v.y, v.a);
    CHECK(fabs(v.x) <= 0.4 + 1e-9 && fabs(v.y) <= 0.4 + 1e-9 && fabs(v.a) <= 1.0 + 1e-9);
  }
}

// A blobfinder looking straight at the given boxes ("pose x y" and colour),
// returning its blobs after a couple of updates.
static std::vector<Stg::ModelBlobfinder::Blob> blobs_seen(unsigned width, const std::string &boxes)
{
  Stg::ModelPosition *r = position_world(
      "position( name \"r\" size [ 0.2 0.2 0.2 ] "
      "blobfinder( image [ " + std::to_string(width) + " 30 ] fov 60 range 8 ) )\n" + boxes);
  if (!r)
    return {};
  Stg::ModelBlobfinder *bf = dynamic_cast<Stg::ModelBlobfinder *>(r->GetChild("blobfinder:0"));
  if (!bf)
    return {};
  bf->Subscribe();
  step(r, 3);
  return bf->GetBlobs();
}

// A one-pixel-wide blobfinder sees what is straight ahead. Its single ray's
// angle was 0/0 (NaN): the field of view divided by (samples - 1).
static void test_blobfinder_single_sample()
{
  const auto blobs = blobs_seen(1, "model( pose [ 2 0 0 0 ] size [ 0.2 1 0.5 ] color \"red\" )");
  fprintf(stderr, "blobs seen with 1 pixel: %zu\n", blobs.size());
  CHECK(blobs.size() == 1);
}

// Two differently coloured boxes side by side make two blobs that meet: the
// second starts at the pixel after the first ends. The scan skipped the
// first pixel of a blob that directly followed another.
static void test_blobfinder_adjacent_blobs()
{
  const unsigned width = 60;
  const auto blobs = blobs_seen(width, "model( pose [ 2 0.25 0 0 ] size [ 0.2 0.5 0.5 ] color \"red\" )\n"
                                       "model( pose [ 2 -0.25 0 0 ] size [ 0.2 0.5 0.5 ] color \"green\" )");
  CHECK(blobs.size() == 2);
  if (blobs.size() != 2)
    return;
  // image columns are mirrored from scan order: convert back
  const unsigned a_first = width - 1 - blobs[0].right, a_last = width - 1 - blobs[0].left;
  const unsigned b_first = width - 1 - blobs[1].right, b_last = width - 1 - blobs[1].left;
  fprintf(stderr, "blob A scan %u..%u, blob B scan %u..%u\n", a_first, a_last, b_first, b_last);
  CHECK(b_first == a_last + 1);
}

int main(int argc, char **argv)
{
  const std::map<std::string, void (*)()> tests = {
    { "dummy_model_global_pose", test_dummy_model_global_pose },
    { "callback_order", test_callback_order },
    { "remove_callback_with_arg", test_remove_callback_with_arg },
    { "callback_add_remove_while_calling", test_callback_add_remove_while_calling },
    { "set_parent_null", test_set_parent_null },
    { "energy_uses_sim_interval", test_energy_uses_sim_interval },
    { "odometry_sideways", test_odometry_sideways },
    { "omni_goto_any_heading", test_omni_goto_any_heading },
    { "goto_speed_limits", test_goto_speed_limits },
    { "blobfinder_single_sample", test_blobfinder_single_sample },
    { "blobfinder_adjacent_blobs", test_blobfinder_adjacent_blobs },
  };
  if (argc != 2 || !tests.count(argv[1])) {
    fprintf(stderr, "usage: %s <test>\n", argv[0]);
    return 2;
  }
  tests.at(argv[1])();
  printf("%s %s\n", failures ? "FAIL" : "PASS", argv[1]);
  return failures ? 1 : 0;
}
