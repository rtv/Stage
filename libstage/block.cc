#include "region.hh"
#include "worldfile.hh"

using namespace Stg;
using std::vector;

static void canonicalize_winding(vector<point_t> &pts);

namespace {
// One block's polygon in world coords, with its global z extent. Used by the
// exact (polygon-level) narrow phase of collision detection — the occupancy
// grid is only the broadphase that nominates candidates sharing a cell.
struct WPoly {
  std::vector<point_t> pts;
  double zmin, zmax;
};

// Do open segments AB and CD properly cross? (Collinear/endpoint-touching is
// measure-zero and not a real area overlap; the containment test below covers
// the case where one polygon pokes into another without an edge crossing.)
inline bool segs_cross(const point_t &a, const point_t &b, const point_t &c, const point_t &d)
{
  auto cross = [](const point_t &o, const point_t &p, const point_t &q) {
    return (p.x - o.x) * (q.y - o.y) - (p.y - o.y) * (q.x - o.x);
  };
  const double d1(cross(c, d, a)), d2(cross(c, d, b));
  const double d3(cross(a, b, c)), d4(cross(a, b, d));
  return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0));
}

// Ray-cast point-in-polygon.
inline bool pt_in_poly(const point_t &p, const std::vector<point_t> &poly)
{
  bool in(false);
  const size_t n(poly.size());
  for (size_t i = 0, j = n - 1; i < n; j = i++) {
    const point_t &a(poly[i]), &b(poly[j]);
    if (((a.y > p.y) != (b.y > p.y)) && (p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x))
      in = !in;
  }
  return in;
}

// Two polygons overlap iff their z extents overlap AND (some edges cross OR one
// contains a vertex of the other). Handles convex and non-convex blocks.
inline bool polys_overlap(const WPoly &A, const WPoly &B)
{
  if (A.zmax < B.zmin || A.zmin > B.zmax)
    return false;
  const size_t na(A.pts.size()), nb(B.pts.size());
  for (size_t i = 0; i < na; ++i)
    for (size_t j = 0; j < nb; ++j)
      if (segs_cross(A.pts[i], A.pts[(i + 1) % na], B.pts[j], B.pts[(j + 1) % nb]))
        return true;
  return pt_in_poly(A.pts[0], B.pts) || pt_in_poly(B.pts[0], A.pts);
}
} // namespace

/** Create a new block. A model's body is a list of these
    blocks. The point data is copied, so pts can safely be freed
    after calling this.*/
Block::Block(BlockGroup *group, const std::vector<point_t> &pts, const Bounds &zrange)
    : group(group), pts(pts), local_z(zrange), global_z(), rendered_cells()
{
  assert(group);
  // canonicalize_winding(this->pts);
}

/** A from-file  constructor */
Block::Block(BlockGroup *group, Worldfile *wf, int entity)
    : group(group), pts(), local_z(), global_z(), rendered_cells()
{
  assert(group);
  assert(wf);
  assert(entity);

  Load(wf, entity);
}

Block::~Block()
{
  UnMap();
}

void Block::Translate(double x, double y)
{
  for (point_t &pt : pts) {
    pt.x += x;
    pt.y += y;
  }

  group->BuildDisplayList();
}

/** Return the value half way between the min and max Y position of
    the polygon points
 */
double Block::CenterY()
{
  // assume the polygon fits in a square a billion m a side
  double min = billion;
  double max = -billion;

  for (const point_t &pt : pts) {
    if (pt.y > max)
      max = pt.y;
    if (pt.y < min)
      min = pt.y;
  }

  // return the value half way between max and min
  return (min + (max - min) / 2.0);
}

/** Return the value half way between the min and max X position of
    the polygon points
 */
double Block::CenterX()
{
  // assume the polygon fits in a square a billion m a side
  double min = billion;
  double max = -billion;

  for (const point_t &pt : pts) {
    if (pt.x > max)
      max = pt.x;
    if (pt.x < min)
      min = pt.x;
  }

  // return the value half way between maxx and min
  return (min + (max - min) / 2.0);
}

/** move the block by the distance required to bring its center to
    the requested position */
void Block::SetCenter(double x, double y)
{
  Translate(x - CenterX(), y - CenterY());
}

/**  move the block by the distance required to bring its center to
     the requested position */
void Block::SetCenterY(double y)
{
  Translate(0, y - CenterY());
}

/** move the block by the distance required to bring its center to
   the requested position */
void Block::SetCenterX(double x)
{
  Translate(x - CenterX(), 0);
}

void Block::SetZ(double min, double max)
{
  local_z.min = min;
  local_z.max = max;

  // force redraw
  group->BuildDisplayList();
}

void Block::AppendTouchingModels(std::set<Model *, ModelIdLess> &touchers)
{
  // this block's polygon in world coords (built once)
  WPoly self;
  WorldPoly(this, self.pts, self.zmin, self.zmax);

  WPoly other;

  // Cell-sharing is only the BROADPHASE; the actual touch is an exact
  // polygon-polygon overlap (incl. z extent), so a coarse grid does not report
  // models that share a big cell but don't physically touch.
  for (Cell *cell : rendered_cells)
    for (Block *block : cell->GetBlocks()) {
      Model *testmod(&block->group->mod);
      if (group->mod.IsRelated(testmod) || touchers.count(testmod))
        continue;
      WorldPoly(block, other.pts, other.zmin, other.zmax);
      if (polys_overlap(self, other))
        touchers.insert(testmod);
    }
}

void Block::WorldPoly(const Block *b, std::vector<point_t> &pts, double &zmin, double &zmax)
{
  const Model &m(b->group->mod);
  const Pose gp(m.GetGlobalPose() + m.geom.pose);
  const double cg(cos(gp.a)), sg(sin(gp.a));
  const size_t n(b->pts.size());
  pts.resize(n);
  for (size_t i = 0; i < n; ++i) {
    pts[i].x = gp.x + b->pts[i].x * cg - b->pts[i].y * sg;
    pts[i].y = gp.y + b->pts[i].x * sg + b->pts[i].y * cg;
  }
  zmin = b->global_z.min;
  zmax = b->global_z.max;
}

Model *Block::TestCollision()
{
  if (!group->mod.vis.obstacle_return)
    return NULL;

  if (global_z.min < 0)
    return group->mod.world->GetGround();

  // this block's polygon in world coords (built once)
  WPoly self;
  WorldPoly(this, self.pts, self.zmin, self.zmax);

  WPoly other;
  Model *hit(NULL);

  // The occupancy grid is only the BROADPHASE: a candidate must share a cell
  // with us. The actual collision is an exact polygon-polygon overlap test, so
  // a coarse grid does not produce false collisions (two robots in the same
  // big cell whose bodies don't actually touch).
  for (Cell *cell : rendered_cells) {
    for (Block *testblock : cell->GetBlocks()) {
      Model *testmod(&testblock->group->mod);

      if ((testmod != &group->mod) && testmod->vis.obstacle_return
          && (!group->mod.IsRelated(testmod))
          // quick z-extent reject before building the candidate polygon
          && testblock->global_z.min <= global_z.max && testblock->global_z.max >= global_z.min) {
        WorldPoly(testblock, other.pts, other.zmin, other.zmax);
        if (polys_overlap(self, other)) {
          hit = testmod;
          break;
        }
      }
    }
    if (hit)
      break;
  }

  return hit;
}

void Block::Map()
{
  // calculate the global pixel coords of the block vertices
  // and render this block's polygon into the world
  group->mod.world->MapPoly(group->mod.LocalToPixels(pts), this);

  // update the block's absolute z bounds at this rendering
  Pose gpose(group->mod.GetGlobalPose());
  gpose.z += group->mod.geom.pose.z;
  global_z.min = local_z.min + gpose.z;
  global_z.max = local_z.max + gpose.z;
}

void Block::UnMap()
{
  for (Cell *cell : rendered_cells)
    cell->RemoveBlock(this);

  rendered_cells.clear();
}

void swap(int &a, int &b)
{
  int tmp = a;
  a = b;
  b = tmp;
}

void Block::Rasterize(uint8_t *data, unsigned int width, unsigned int height, meters_t cellwidth,
                      meters_t cellheight)
{
  // printf( "rasterize block %p : w: %u h: %u  scale %.2f %.2f  offset %.2f
  // %.2f\n",
  //	 this, width, height, scalex, scaley, offsetx, offsety );

  const size_t pt_count = pts.size();
  for (size_t i = 0; i < pt_count; ++i) {
    // convert points from local to model coords
    point_t mpt1 = pts[i]; // BlockPointToModelMeters( pts[i] );
    point_t mpt2 = pts[(i + 1) % pt_count]; // BlockPointToModelMeters( pts[(i+1)%pt_count] );

    // record for debug visualization
    group->mod.rastervis.AddPoint(mpt1.x, mpt1.y);

    // shift to the bottom left of the model
    mpt1.x += group->mod.geom.size.x / 2.0;
    mpt1.y += group->mod.geom.size.y / 2.0;
    mpt2.x += group->mod.geom.size.x / 2.0;
    mpt2.y += group->mod.geom.size.y / 2.0;

    // convert from meters to cells
    point_int_t a(floor(mpt1.x / cellwidth), floor(mpt1.y / cellheight));
    point_int_t b(floor(mpt2.x / cellwidth), floor(mpt2.y / cellheight));

    // render a line in the output bitmap for this edge, from mpt1
    // to mpt2
    bool steep = abs(b.y - a.y) > abs(b.x - a.x);
    if (steep) {
      swap(a.x, a.y);
      swap(b.x, b.y);
    }

    if (a.x > b.x) {
      swap(a.x, b.x);
      swap(a.y, b.y);
    }

    double dydx = (double)(b.y - a.y) / (double)(b.x - a.x);
    double y = a.y;
    for (int x = a.x; x <= b.x; ++x) {
      if (steep) {
        if (!(floor(y) >= 0))
          continue;
        if (!(floor(y) < (int)width))
          continue;
        if (!(x >= 0))
          continue;
        if (!(x < (int)height))
          continue;
      } else {
        if (!(x >= 0))
          continue;
        if (!(x < (int)width))
          continue;
        if (!(floor(y) >= 0))
          continue;
        if (!(floor(y) < (int)height))
          continue;
      }

      if (steep)
        data[(int)floor(y) + (x * width)] = 1;
      else
        data[x + ((int)floor(y) * width)] = 1;
      y += dydx;
    }
  }
}

void Block::DrawTop()
{
  // draw the top of the block - a polygon at the highest vertical
  // extent

  glBegin(GL_POLYGON);
  for (const point_t &pt : pts)
    glVertex3f(pt.x, pt.y, local_z.max);
  glEnd();
}

void Block::DrawSides()
{
  // construct a strip that wraps around the polygon
  glBegin(GL_QUAD_STRIP);

  for (const point_t &pt : pts) {
    glVertex3f(pt.x, pt.y, local_z.max);
    glVertex3f(pt.x, pt.y, local_z.min);
  }
  // close the strip
  glVertex3f(pts[0].x, pts[0].y, local_z.max);
  glVertex3f(pts[0].x, pts[0].y, local_z.min);
  glEnd();
}

void Block::DrawFootPrint()
{
  glBegin(GL_POLYGON);
  for (const point_t &pt : pts)
    glVertex2f(pt.x, pt.y);
  glEnd();
}

void Block::DrawSolid(bool)
{
  DrawSides();
  DrawTop();
}

void Block::Load(Worldfile *wf, int entity)
{
  const size_t pt_count = wf->ReadInt(entity, "points", 0);

  char key[256];
  for (size_t p = 0; p < pt_count; ++p) {
    snprintf(key, sizeof(key), "point[%d]", (int)p);

    point_t pt(0, 0);
    wf->ReadTuple(entity, key, 0, 2, "ll", &pt.x, &pt.y);
    pts.push_back(pt);
  }

  canonicalize_winding(pts);

  wf->ReadTuple(entity, "z", 0, 2, "ll", &local_z.min, &local_z.max);
}

/////////////////////////////////////////////////////////////////////////////////////////
// utility functions to ensure block winding is consistent and matches OpenGL's
// default

static
    /// util; puts angle into [0, 2pi)
    void
    positivize(radians_t &angle)
{
  while (angle < 0)
    angle += 2 * M_PI;
}

static
    /// util; puts angle into -pi/2, pi/2
    void
    pi_ize(radians_t &angle)
{
  while (angle < -M_PI)
    angle += 2 * M_PI;
  while (M_PI < angle)
    angle -= 2 * M_PI;
}

static
    /// util; How much was v1 rotated to get to v2?
    radians_t
    angle_change(point_t v1, point_t v2)
{
  radians_t a1 = atan2(v1.y, v1.x);
  positivize(a1);

  radians_t a2 = atan2(v2.y, v2.x);
  positivize(a2);

  radians_t angle_change = a2 - a1;
  pi_ize(angle_change);

  return angle_change;
}

static
    /// util; find vectors between adjacent points, pts[next] - pts[cur]
    vector<point_t>
    find_vectors(vector<point_t> const &pts)
{
  vector<point_t> vs;
  assert(2 <= pts.size());
  for (unsigned i = 0, n = pts.size(); i < n; ++i) {
    unsigned j = (i + 1) % n;
    vs.push_back(point_t(pts[j].x - pts[i].x, pts[j].y - pts[i].y));
  }
  assert(vs.size() == pts.size());
  return vs;
}

static
    /// util; finds sum of angle changes, from each vertex to the
    /// next one (in current ordering), wrapping around.
    radians_t
    angles_sum(vector<point_t> const &vs)
{
  radians_t angle_sum = 0;
  for (unsigned i = 0, n = vs.size(); i < n; ++i) {
    unsigned j = (i + 1) % n;
    angle_sum += angle_change(vs[i], vs[j]);
  }
  return angle_sum;
}

static
    /// Util
    bool
    is_canonical_winding(vector<point_t> const &ps)
{
  return (0 < angles_sum(find_vectors(ps)));
}

static
    /// util; sums angle changes to see whether it's 2pi or -2pi.
    /// 2pi is counter-clockwise winding (which OpenGL requires),
    /// -2pi is clockwise. Reverses <pts> when winding is clockwise.
    // Note that a simple line that doubles back on itself has an
    // angle sum of 0, but that's intrinsic to a line - its winding could
    // be either way.
    void
    canonicalize_winding(vector<point_t> &ps)
{
  if (not is_canonical_winding(ps)) {
    std::reverse(ps.begin(), ps.end());
  }
}
