///////////////////////////////////////////////////////////////////////////
//
// File: model_ranger.cc
// Author: Richard Vaughan
// Date: 10 June 2004
//
// CVS info:
//  $Source:
//  /home/tcollett/stagecvs/playerstage-cvs/code/stage/libstage/model_ranger.cc,v
//  $
//  $Author: rtv $
//  $Revision$
//
///////////////////////////////////////////////////////////////////////////

/**
   @ingroup model
   @defgroup model_ranger Ranger model
   The ranger model simulates an array of sonar or infra-red (IR) range sensors.

   API: Stg::ModelRanger

   <h2>Worldfile properties</h2>

   @par Summary and default values

   @verbatim
   ranger
   (
   # ranger-specific properties

   sensor (
   pose [ x y z a ]
   size [  x y z ]
   fov a
   range [min max]
   noise [range_const range_prop angular]
   )

   # generic model properties with non-default values
   watts 2.0
   color_rgba [ 0 1 0 0.15 ]
   )

   @endverbatim

   @par Notes

   The ranger model allows configuration of the pose, size and view parameters
   of each transducer seperately (using spose[index], ssize[index] and
   sview[index]). However, most users will set a common size and view (using
   ssize and sview), and just specify individual transducer poses.

   @par Details

   - pose[\<transducer index\>] [ x:<float> y:<float> theta:<float> ]\n
   pose of the transducer relative to its parent.
   - ssize [float float]
   - [x y]
   - size in meters. Has no effect on the data, but controls how the sensor
   looks in the Stage window.
   - size[\<transducer index\>] [float float]
   -  per-transducer version of the ssize property. Overrides the common
   setting.
   - sview [float float float]
   - [range_min range_max fov]
   - minimum range and maximum range in meters, field of view angle in degrees.
   Currently fov has no effect on the sensor model, other than being shown in
   the confgiuration graphic for the ranger device.
   - noise [range_const range_prop angular]
   - noise for range readings: constant noise in meters, proportional noise,
   angular noise in degrees
   - sview[\<transducer index\>] [float float float]
   - per-transducer version of the sview property. Overrides the common setting.

*/

//#define DEBUG 1

#include "option.hh"
#include "stage.hh"
#include "worldfile.hh"

using namespace Stg;

static const watts_t RANGER_WATTSPERSENSOR = 0.2;
static const Stg::Size RANGER_SIZE(0.15, 0.15, 0.2); // SICK LMS size

// static const Color RANGER_COLOR( 0,0,1 );
static const Color RANGER_CONFIG_COLOR(0, 0, 0.5);
// static const Color RANGER_GEOM_COLOR( 1,0,1 );

// static members
Option ModelRanger::Vis::showTransducers("Ranger transducers", "show_ranger_transducers", "", false,
                                         NULL);
Option ModelRanger::Vis::showArea("Ranger area", "show_ranger_ranges", "", true, NULL);
Option ModelRanger::Vis::showStrikes("Ranger strikes", "show_ranger_strikes", "", false, NULL);
Option ModelRanger::Vis::showFov("Ranger FOV", "show_ranger_fov", "", false, NULL);
// Option ModelRanger::Vis::showBeams( "Ranger beams", "show_ranger_beams", "",
// false, NULL );

ModelRanger::ModelRanger(World *world, Model *parent, const std::string &type)
    : Model(world, parent, type), vis(world)
{
 PRINT_DEBUG2("Constructing ModelRanger %u (%s)\n", id, type.c_str());

 // assert that Update() is reentrant for this derived model
 thread_safe = true; // experiment: rangers run on worker threads

  this->SetColor(RANGER_CONFIG_COLOR);

  // remove the polygon: ranger has no body
  this->ClearBlocks();

  this->SetGeom(Geom(Pose(), RANGER_SIZE));

  AddVisualizer(&vis, true);
}

ModelRanger::~ModelRanger()
{
}

void ModelRanger::Startup(void)
{
  Model::Startup();
  this->SetWatts(RANGER_WATTSPERSENSOR * sensors.size());
}

void ModelRanger::Shutdown(void)
{
  PRINT_DEBUG("ranger shutdown");

  this->SetWatts(0);

  Model::Shutdown();
}

void ModelRanger::LoadSensor(Worldfile *wf, int entity)
{
  Sensor s;
  s.Load(wf, entity);
  sensors.push_back(s);
}

void ModelRanger::Sensor::Load(Worldfile *wf, int entity)
{
  pose.Load(wf, entity, "pose");
  size.Load(wf, entity, "size");
  range.Load(wf, entity, "range");
  fov = wf->ReadAngle(entity, "fov", fov);
  sample_count = wf->ReadInt(entity, "samples", sample_count);

  wf->ReadTuple(entity, "noise", 0, 3, "lfa", &range_noise_const, &range_noise, &angle_noise);
  color.Load(wf, entity);
}

static bool ranger_match(Model *hit, const Model *finder, const void *dummy)
{
  (void)dummy; // avoid warning about unused var

  // Ignore the model that's looking and things that are invisible to
  // rangers

  // small optimization to avoid recursive Model::IsRelated call in common cases
  if ((hit == finder->Parent()) || (hit == finder))
    return false;

  return ((!hit->IsRelated(finder)) && (sgn(hit->vis.ranger_return) != -1));
}

#include <random>

// Per-thread PRNG for ranger noise. ModelRanger ran on the main thread
// until thread_safe became true; now Sensor::Update runs on worker
// threads. The old code used rand() and a function-static Box-Muller
// spare — both unsafe under concurrent calls. Each thread gets its own
// RNG seeded from Stg::rng_seed (--seed, or the clock) and the thread
// index, so streams are decorrelated across threads, reproducible for a
// given seed, and different between unseeded runs. Seeded on first use,
// which happens after main() has set rng_seed.
static std::mt19937 &ranger_rng()
{
  static thread_local std::mt19937 rng = [] {
    std::seed_seq seq{Stg::rng_seed, static_cast<uint32_t>(Stg::stage_thread_id), 0xC0FFEEu};
    return std::mt19937(seq);
  }();
  return rng;
}

// Returns random numbers in range [-1.0, 1.0). Matches the old
// rand()%1000 quantization to keep the noise distribution unchanged.
double simpleNoise()
{
  std::uniform_int_distribution<int> d(0, 999);
  return 2 * (d(ranger_rng()) * 0.001 - 0.5);
}

#define TWO_PI (M_PI + M_PI)
// Box-Muller gaussian noise. The spare-result state is thread_local
// because Sensor::Update is invoked concurrently from worker threads.
template <class Scalar_t> Scalar_t generateGaussianNoise(Scalar_t variance)
{
  static thread_local bool haveSpare = false;
  static thread_local Scalar_t rand1, rand2;

  if (haveSpare) {
    haveSpare = false;
    return sqrt(variance * rand1) * sin(rand2);
  }

  haveSpare = true;

  std::uniform_real_distribution<Scalar_t> d(0, 1);
  rand1 = d(ranger_rng());
  if (rand1 < 1e-100)
    rand1 = 1e-100;
  rand1 = -2 * log(rand1);
  rand2 = d(ranger_rng()) * TWO_PI;

  return sqrt(variance * rand1) * cos(rand2);
}

void ModelRanger::Update(void)
{
  // raytrace new range data for all sensors
  for (Sensor &s : sensors)
    s.Update(this);

  Model::Update();
}

void ModelRanger::Sensor::Update(ModelRanger *mod)
{
  // these sizes change very rarely, so this is very cheap
  ranges.resize(sample_count);
  intensities.resize(sample_count);
  bearings.resize(sample_count);

  // make the first and last rays exactly at the extremes of the FOV
  const double sample_incr(fov / std::max(sample_count - 1, (unsigned int)1));

  // find the global origin of our first emmitted ray
  const double start_angle = (sample_count > 1 ? -fov / 2.0 : 0.0);

  // find the origin and heading of the first ray
  Pose rayorg(pose);
  rayorg.a += start_angle;
  rayorg.z += size.z / 2.0;
  rayorg = mod->LocalToGlobal(rayorg);

  // set up a ray to trace
  Ray ray(mod, rayorg, range.max, ranger_match, NULL, true);

  // Maintain (sina, cosa) of the ray heading via rotation-by-sample_incr
  // recurrence so that Raytrace doesn't compute sin/cos per sample.
  //   sin(a+d) = sin(a)·cos(d) + cos(a)·sin(d)
  //   cos(a+d) = cos(a)·cos(d) - sin(a)·sin(d)
  // Drift accumulates as O(N·ε), negligible for typical N (tens to hundreds).
  // For single-sample sensors (e.g. IR rangers) the recurrence is never
  // advanced — skip the sind/cosd computation entirely.
  double sina(sin(ray.origin.a));
  double cosa(cos(ray.origin.a));
  double sind(0.0), cosd(1.0);
  if (sample_count > 1) {
    sind = sin(sample_incr);
    cosd = cos(sample_incr);
  }

  for (size_t t(0); t < sample_count; t++) {
    RaytraceResult res;
    if (angle_noise != 0.0) {
      // Per-sample angle perturbation. Linear approximation:
      //   sin(a+δ) ≈ sin(a)+δ·cos(a),  cos(a+δ) ≈ cos(a)-δ·sin(a)
      // accurate to O(δ²); δ is at most a few mrad for realistic noise.
      const double delta(sample_incr * angle_noise * simpleNoise() * 0.5);
      res = mod->world->Raytrace(ray, sina + delta * cosa, cosa - delta * sina);
    } else {
      res = mod->world->Raytrace(ray, sina, cosa);
    }

    // Range error: Gaussian with variance = constant + (proportional · r)².
    // This is the standard "additive + range-proportional" Gaussian
    // model used in robotics literature (Thrun/Burgard/Fox); independent
    // Gaussian sources sum in variance. NOTE — semantic change for the
    // range_noise[1] worldfile parameter: it is now σ of a Gaussian, not
    // the half-width of a uniform distribution. For the same parameter
    // value the new noise is √3 (≈1.73) times louder than the old.
    // Most existing worlds set both noise terms to 0 and are unaffected.
    if (res.range < this->range.max
        && (range_noise_const != 0.0 || range_noise != 0.0)) {
      const double prop(range_noise * res.range);
      const double sigma2(range_noise_const + prop * prop);
      ranges[t] = res.range + generateGaussianNoise(sigma2);
    } else {
      ranges[t] = res.range;
    }

    intensities[t] = res.mod ? res.mod->vis.ranger_return : 0.0;
    bearings[t] = start_angle + ((double)t) * sample_incr;

    // Advance (sina, cosa) by sample_incr for the next sample
    const double next_sina(sina * cosd + cosa * sind);
    const double next_cosa(cosa * cosd - sina * sind);
    sina = next_sina;
    cosa = next_cosa;

    // keep ray.origin.a in sync; Raytrace stores result.pose = r.origin on hit
    ray.origin.a += sample_incr;
  }
}

std::string ModelRanger::Sensor::String() const
{
  char buf[256];
  snprintf(buf, 256, "[ samples %u, range [%.2f %.2f] fov %.2f color [%.2f %.2f %.2f %.2f]",
           sample_count, range.min, range.max, fov, color.r, color.g, color.b, color.a);
  return (std::string(buf));
}

typedef struct { GLfloat x; GLfloat y; } glpoint_t;
  
void ModelRanger::Sensor::Visualize(ModelRanger::Vis *vis, ModelRanger *rgr) const
{
  // glTranslatef( 0,0, ranger->GetGeom().size.z/2.0 ); // shoot the ranger beam
  // out at the right height

  glPushMatrix();

  Gl::pose_shift(pose);

  const double sample_fov = fov / sample_count;
  
  if (vis->showTransducers) {
    rgr->PushColor(color);    
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    glRectf(-size.x / 2.0, -size.y / 2.0, size.x / 2.0, size.y / 2.0);
    rgr->PopColor();
  }
  
  if (vis->showFov)
    {
      if (sample_count == 1)
	{
	  rgr->PushColor(color);
	  glBegin( GL_LINES );
	  glVertex2f( 0,0 );
	  glVertex2f( range.max, 0 );
	  glEnd();
	  rgr->PopColor();
	}
      else
	{    
	  glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
	  Color c = color;
	  c.a = 0.5;
	  rgr->PushColor(c);
	  glBegin( GL_POLYGON );
	  
	  glVertex2f( 0,0 );
	  
	  for (size_t s(0); s < sample_count; s++) {
	    const double ray_angle = (((double)s)-0.5) * sample_fov - fov / 2.0;      
	    const GLfloat x = range.max * cos(ray_angle);
	    const GLfloat y = range.max * sin(ray_angle);
	    
	    glVertex2f( x, y );
	  }
	  
	  glVertex2f( 0,0 );
	  
	  glEnd();
	  
	  rgr->PopColor();
	}
    }
  
  std::vector<glpoint_t> verts( sample_count );
  
  if (sample_count == 1) {
    // only one sample, so we fake up some beam width for beauty
    const double sidelen = ranges[0];
    const double da = fov / 2.0;
    
    verts.resize(3);
    verts[0].x = 0;
    verts[0].y = 0;
    verts[1].x = sidelen * cos(-da);
    verts[1].y = sidelen * sin(-da);
    verts[2].x = sidelen * cos(+da);
    verts[2].y = sidelen * sin(+da);
  } else {
    for (size_t s(0); s < sample_count; s++) {
      const double ray_angle = (((double)s)-0.5) * sample_fov - fov / 2.0;
      verts[s].x = (float)(ranges[s] * cos(ray_angle));
      verts[s].y = (float)(ranges[s] * sin(ray_angle));
    }
  }
  
  if (vis->showArea) {        
    // draw the filled polygon in transparent blue
    glEnable( GL_BLEND );
    glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
    
    glDepthMask(GL_FALSE);
    glPolygonMode(GL_FRONT, GL_FILL);
    Color c = color;
    c.a = 0.1; // some alpha
    rgr->PushColor(c);
    
    glBegin( GL_POLYGON );
    glVertex2f( 0,0 );
    
    for (const glpoint_t &pt : verts)
      glVertex2f( pt.x, pt.y );

    glVertex2f( 0,0 );
    glEnd();
    
    rgr->PopColor();
    glDepthMask(GL_TRUE);
  }
      
  if (vis->showStrikes) {
    rgr->PushColor(Color::blue); // solid color
    glPointSize(2);

    glBegin( GL_POINTS );
    for (const glpoint_t &pt : verts)
      glVertex2f( pt.x, pt.y );
    glEnd();
      
    rgr->PopColor();
  }
 
  glPopMatrix();
}

void ModelRanger::Print(char *prefix) const
{
  Model::Print(prefix);

  printf("\tRanges ");
  for (size_t i(0); i < sensors.size(); i++) {
    printf("[ ");
    for (size_t j(0); j < sensors[i].ranges.size(); j++)
      printf("%.2f ", sensors[i].ranges[j]);

    printf(" ]");
  }

  printf("\n\tIntensities ");
  for (size_t i(0); i < sensors.size(); i++) {
    printf("[ ");
    for (size_t j(0); j < sensors[i].intensities.size(); j++)
      printf("%.2f ", sensors[i].intensities[j]);

    printf(" ]");
  }
  puts("");
}

// VIS -------------------------------------------------------------------

ModelRanger::Vis::Vis(World *world) : Visualizer("Ranger", "ranger_vis")
{
  world->RegisterOption(&showArea);
  world->RegisterOption(&showStrikes);
  world->RegisterOption(&showFov);
  // world->RegisterOption( &showBeams );
  world->RegisterOption(&showTransducers);
}

void ModelRanger::Vis::Visualize(Model *mod, Camera *cam)
{
  (void)cam; // avoid warning about unused var

  ModelRanger *ranger(dynamic_cast<ModelRanger *>(mod));

  const std::vector<Sensor> &sensors(ranger->GetSensors());

  for (const Sensor &s : sensors)
    s.Visualize(this, ranger);

  const size_t sensor_count = sensors.size();

  if (showTransducers) {
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    ranger->PushColor(0, 0, 0, 1);

    for (size_t s(0); s < sensor_count; s++) {
      const Sensor &rngr(sensors[s]);

      glPointSize(4);
      glBegin(GL_POINTS);
      glVertex3f(rngr.pose.x, rngr.pose.y, rngr.pose.z);
      glEnd();

      char buf[8];
      snprintf(buf, 8, "%d", (int)s);
      Gl::draw_string(rngr.pose.x, rngr.pose.y, rngr.pose.z, buf);
    }
    ranger->PopColor();
  }
}
