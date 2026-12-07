/**
  \defgroup stage The Stage standalone robot simulator.

  USAGE:  stage [options] <worldfile1> [worldfile2 ... ]

  Available [options] are:

    --clock          : print simulation time periodically on standard output
    -c               : equivalent to --clock

    --gui            : run WITHOUT a GUI (legacy name; see -g)
    -g               : equivalent to --gui

    --args "str"     : argument string passed to all controllers
    -a "str"         : equivalent to --args

    --seed N         : seed for all PRNGs (default: time(NULL) — non-deterministic)
    -s N             : equivalent to --seed

    --quit-after T   : override worldfile quit_time with T simulated seconds
    -q T             : equivalent to --quit-after

    --threads N      : override worldfile `threads` with N worker threads
    -t N             : equivalent to --threads

    --interval-sim N : override worldfile `interval_sim` with N milliseconds

    --dump-poses     : at quit, print every model's global pose to stderr
                       in token-sorted order. Useful for byte-identical
                       regression checks: pair with --seed and --threads 1.

    --help / -h / -?
 */

#include <getopt.h>
#include <stdlib.h>

#include "config.h"
#include "stage.hh"
using namespace Stg;

const char *USAGE =
  "USAGE:  stage [options] <worldfile1> [worldfile2 ... worldfileN]\n"
  "Available [options] are:\n"
  "  --clock, -c              : print simulation time on stdout periodically\n"
  "  --gui, -g                : run WITHOUT a GUI\n"
  "  --args STR, -a STR       : argument string for controllers\n"
  "  --seed N, -s N           : deterministic PRNG seed (default: time(NULL))\n"
  "  --quit-after T, -q T     : override worldfile quit_time (simulated seconds)\n"
  "  --threads N, -t N        : override worldfile threads (worker thread count)\n"
  "  --interval-sim MS        : override worldfile interval_sim (milliseconds)\n"
  "  --dump-poses             : print every model's global pose to stderr at quit\n"
  "  --help, -h, -?           : print this message";

static struct option longopts[] = {
  { "gui",          no_argument,        NULL,  'g' },
  { "clock",        no_argument,        NULL,  'c' },
  { "help",         no_argument,        NULL,  'h' },
  { "args",         required_argument,  NULL,  'a' },
  { "seed",         required_argument,  NULL,  's' },
  { "quit-after",   required_argument,  NULL,  'q' },
  { "threads",      required_argument,  NULL,  't' },
  { "interval-sim", required_argument,  NULL,  1001 },
  { "dump-poses",   no_argument,        NULL,  1002 },
  { NULL, 0, NULL, 0 }
};

int main(int argc, char *argv[])
{
  // initialize libstage - call this first
  Stg::Init(&argc, &argv);

  printf("%s %s ", PROJECT, VERSION);

  int ch = 0, optindex = 0;
  bool usegui = true;
  bool showclock = false;

  // Override defaults. -1 / NaN means "leave worldfile value alone".
  long override_seed = -1;
  double override_quit_after = -1.0;
  int override_threads = -1;
  double override_interval_sim_ms = -1.0;
  bool dump_poses = false;

  while ((ch = getopt_long(argc, argv, "a:cghq:s:t:?", longopts, &optindex)) != -1) {
    switch (ch) {
    case 'a': World::ctrlargs = std::string(optarg); break;
    case 'c': showclock = true; printf("[Clock enabled]"); break;
    case 'g': usegui = false; printf("[GUI disabled]"); break;
    case 's':
      override_seed = strtol(optarg, NULL, 10);
      printf("[seed %ld]", override_seed);
      break;
    case 'q':
      override_quit_after = strtod(optarg, NULL);
      printf("[quit_time %.3g]", override_quit_after);
      break;
    case 't':
      override_threads = (int)strtol(optarg, NULL, 10);
      printf("[threads %d]", override_threads);
      break;
    case 1001:
      override_interval_sim_ms = strtod(optarg, NULL);
      printf("[interval_sim %.3g ms]", override_interval_sim_ms);
      break;
    case 1002:
      dump_poses = true;
      printf("[dump-poses]");
      break;
    case 'h':
    case '?':
      puts(USAGE);
      break;
    default:
      printf("unhandled option %c\n", ch);
      puts(USAGE);
    }
  }

  // Seed every libc PRNG BEFORE any World is constructed: model integration
  // error, controllers and other init-time randomness pull from these.
  // Controllers must not reseed them, or --seed stops being reproducible.
  const long seed(override_seed >= 0 ? override_seed : (long)time(NULL));
  srand48(seed);
  srand((unsigned)seed);
  srandom((unsigned)seed);
  Stg::rng_seed = static_cast<uint32_t>(seed);

  puts(""); // end the first start-up line

  // arguments at index [optindex] and later are not options, so they
  // must be world file names
  optindex = optind;
  while (optindex < argc) {
    if (optindex > 0) {
      const char *worldfilename = argv[optindex];
      World *world = (usegui ? new WorldGui(400, 300, worldfilename) : new World(worldfilename));

      // Apply overrides before Load() reads the worldfile. Load's
      // post-hook will respect these if they're set (see World::Load).
      if (override_threads >= 0)
        world->SetOverrideThreads(override_threads);
      if (override_quit_after >= 0)
        world->SetOverrideQuitTime(override_quit_after);
      if (override_interval_sim_ms >= 0)
        world->SetOverrideIntervalSim(override_interval_sim_ms);
      if (dump_poses)
        world->SetDumpPosesOnQuit(true);

      if (!world->Load(worldfilename)) {
        // A parser test file ("test 1") is dumped instead of simulated;
        // that is success, not failure.
        if (world->IsTestFile())
          return EXIT_SUCCESS;
        // World::Load has already printed the reason. Without this, a bad
        // filename left the GUI-less sim waiting forever on an empty world.
        fprintf(stderr, "stage: failed to load world file \"%s\"\n", worldfilename);
        return EXIT_FAILURE;
      }
      world->ShowClock(showclock);

      if (!world->paused)
        world->Start();
    }
    optindex++;
  }

  World::Run();

  puts("\n[Stage: done]");

  return EXIT_SUCCESS;
}
