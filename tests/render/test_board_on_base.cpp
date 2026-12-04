// SPDX-License-Identifier: GPL-3.0-or-later
//
// M25.7b: the board stays on its base. The deployed board - its squares, its pieces and,
// on a 2-D shape, its sheet - sits exactly where its slab says it is, in every state the
// play-test reached: settled, through deploys, stows and relayouts, after SHAPE on/off
// with a slide, AXES / INITIAL, 2-D/3-D, VR and back, a resize, undo/reset, and with the
// adjacent boards on. The drawn board is the renderer's own output (`buildInstances`,
// then the carry the front end applies); the mount is the slab pose `appendRig` draws
// from; the rig follows the session through `RigFollow`, the front end's own code. No
// GPU.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#ifdef CB_HAVE_IMGUI

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <numeric>
#include <string>
#include <string_view>
#include <vector>

#include "app/screen_transition.hpp"
#include "app/session.hpp"
#include "app/settings.hpp"
#include "render/board_renderer.hpp"
#include "render/lab_rig.hpp"
#include "render/play_surface.hpp"
#include "render/shape_sequence.hpp"
#include "render/slab_skin.hpp"
#include "support/variants.hpp"
#include "view/adjacent.hpp"
#include "view/neural_vr.hpp"

using namespace cb;
using namespace cb::render;

namespace {

LabScene shippedLab() {
  auto doc = io::loadLabDoc(std::filesystem::path(CB_SOURCE_DIR) / "assets/lab/lab.toml");
  REQUIRE(doc);
  auto lab = LabScene::create(*doc);
  REQUIRE(lab);
  std::vector<std::uint32_t> ranges(lab->fileMeshes().size());
  std::iota(ranges.begin(), ranges.end(), 0u);
  lab->setFileRanges(ranges);
  return std::move(*lab);
}

std::vector<std::string> shippedVariants() {
  std::vector<std::string> names;
  for (const auto& e : std::filesystem::directory_iterator(
           std::filesystem::path(CB_SOURCE_DIR) / "variants"))
    if (e.is_regular_file() && e.path().extension() == ".toml")
      names.push_back(e.path().stem().string());
  std::sort(names.begin(), names.end());
  return names;
}

view::Vec3 rotate(const std::array<float, 4>& q, const view::Vec3& v) {
  const view::Vec3 axis{q[0], q[1], q[2]};
  const auto t = view::cross(axis, v) * 2;
  return v + t * q[3] + view::cross(axis, t);
}
std::array<float, 4> inverse(const std::array<float, 4>& q) {
  return {-q[0], -q[1], -q[2], q[3]};
}

/// 0.5 mm and 0.05 degrees, the tolerance once settled; board units per metre scale with
/// the lab.
constexpr float kToleranceMetres = 0.0005f;
constexpr float kToleranceDegrees = 0.05f;

/// The worst offset between the drawn board and its mount seen so far.
struct Offset {
  float metres{0};
  float degrees{0};
  std::string where;
  int frames{0};
  void take(float m, float d, const std::string& at) {
    ++frames;
    if (m > metres || d > degrees) where = at;
    metres = std::max(metres, m);
    degrees = std::max(degrees, d);
  }
};

/// One drawn frame's board against its slabs. Each square (a cell instance, or on a shape
/// the centroid of its sheet vertices) and each piece (in the slab's plane) is compared
/// with where the slab's pose puts its cell's place at rest (`home`): pose centre + pose
/// orientation x (home - hang centre). Slabs on their way into or out of a bay (edge
/// on, shrunk to its size) are skipped; everything else - clamped, travelling face up,
/// swinging - is measured. `angle` is the turn between the drawn and the expected line
/// through each slab's first and last cell.
struct FrameOffset {
  float metres{0}, degrees{0};
  int measured{0};
};
FrameOffset measure(const InstanceSet& drawn, const RigLayout& layout,
                    const std::vector<view::SlabPose>& poses,
                    const std::map<CellId, view::Vec3>& place) {
  FrameOffset out;
  const float perMetre = kCellsPerMetre * layout.xform.labScale;
  const auto slabOf = [&](CellId c) -> int {
    if (c >= layout.cellSlab.size()) return -1;
    const auto s = layout.cellSlab[c];
    if (s >= layout.slabs.size() || s >= poses.size()) return -1;
    const auto& pose = poses[s];
    if (pose.inBay) return -1;
    if (!pose.clamped && std::abs(pose.quat[3]) < 0.9995f) return -1;  // edge-on, shrunk
    return static_cast<int>(s);
  };
  const auto expected = [&](CellId c, int s) {
    const auto& pose = poses[static_cast<std::size_t>(s)];
    const auto& hang = layout.paths[static_cast<std::size_t>(s)].hangCentre;
    return pose.centre + rotate(pose.quat, place.at(c) - hang);
  };
  // Where each square is drawn.
  std::map<CellId, view::Vec3> square;
  std::map<CellId, int> count;
  std::vector<bool> surfaceDraw(drawn.instances.size(), false);
  if (!drawn.surfaceVertices.empty()) {
    if (drawn.surfaceInstance < surfaceDraw.size())
      surfaceDraw[drawn.surfaceInstance] = true;
    for (const auto& d : drawn.surfaceDraws)
      if (d.instance < surfaceDraw.size()) surfaceDraw[d.instance] = true;
  }
  for (std::size_t k = 0; k < drawn.instances.size(); ++k) {
    const auto& i = drawn.instances[k];
    if (surfaceDraw[k]) continue;
    const int fx = static_cast<int>(std::lround(i.fxCell));
    if (fx < 2) continue;
    const auto c = static_cast<CellId>(fx / 2 - 1);
    if (!place.count(c)) continue;
    const int s = slabOf(c);
    if (s < 0) continue;
    const view::Vec3 at{i.center[0], i.center[1], i.center[2]};
    const auto& pose = poses[static_cast<std::size_t>(s)];
    const auto local = rotate(inverse(pose.quat), at - expected(c, s));
    if (fx % 2 == 0) {
      square[c] = at;
      count[c] = 1;
      out.metres = std::max(out.metres, view::length(local) / perMetre);
    } else {
      // A piece stands on its square: only its place in the slab's plane is fixed.
      out.metres = std::max(out.metres, std::hypot(local.x, local.y) / perMetre);
    }
    ++out.measured;
  }
  for (const auto& v : drawn.surfaceVertices) {
    const float tag = std::abs(v.panelCoord[2]);
    if (tag < 3.0f) continue;
    const auto c = static_cast<CellId>(std::lround((tag - 1.0f) * 0.5f) - 1);
    if (!place.count(c) || slabOf(c) < 0) continue;
    auto& sum = square[c];
    sum = sum + view::Vec3{v.pos[0], v.pos[1], v.pos[2]};
    ++count[c];
  }
  for (auto& [c, at] : square) {
    if (count[c] > 1) {
      at = at * (1.0f / static_cast<float>(count[c]));
      const int s = slabOf(c);
      const auto& pose = poses[static_cast<std::size_t>(s)];
      const auto local = rotate(inverse(pose.quat), at - expected(c, s));
      out.metres = std::max(out.metres, std::hypot(local.x, local.y) / perMetre);
      ++out.measured;
    }
  }
  // The turn of each slab's board: its first and last measured square.
  std::map<int, std::pair<CellId, CellId>> ends;
  for (const auto& [c, at] : square) {
    const int s = slabOf(c);
    auto it = ends.find(s);
    if (it == ends.end())
      ends[s] = {c, c};
    else
      it->second.second = c;
  }
  for (const auto& [s, e] : ends) {
    if (e.first == e.second) continue;
    const auto d = square[e.second] - square[e.first];
    const auto x = expected(e.second, s) - expected(e.first, s);
    if (view::length(d) < 1e-3f || view::length(x) < 1e-3f) continue;
    // In the slab's plane: a sheet's centroids may sit at another height than the cells.
    const auto& q = poses[static_cast<std::size_t>(s)].quat;
    auto dl = rotate(inverse(q), d), xl = rotate(inverse(q), x);
    dl.z = xl.z = 0;
    const float c =
        std::clamp(view::dot(view::normalize(dl), view::normalize(xl)), -1.0f, 1.0f);
    out.degrees = std::max(out.degrees, std::acos(c) * 57.29578f);
  }
  return out;
}

/// A lab game, driven the way the front end drives it: the session and settings change,
/// the rig follows (`RigFollow`), each frame is the renderer's board carried by the rig.
struct LabGame {
  const LabScene& lab;
  std::unique_ptr<app::Session> session;
  app::Settings settings;
  RigFollow rig;
  double now{0};
  BoardRenderer renderer;
  Offset worst;
  std::string name;

  LabGame(const LabScene& l, const std::string& variant) : lab(l), name(variant) {
    auto s = app::Session::create(test::loadVariant(variant));
    REQUIRE(s);
    session = std::move(*s);
    renderer.setTheme(view::Theme::manifold());
    settings.boardOnSlab = true;
    settings.geometryFormed = 0;  // SHAPE off: the front end eases it from 0
  }
  const VariantSpec& v() const { return session->variant(); }
  bool surface() const {
    return (settings.geometryView || settings.geometryFormed > 1e-4f) &&
           !settings.flatView && hasPlaySurface(v());
  }
  bool stacked() const { return surface() && v().dims.dims() >= 3; }
  bool physical() const { return !view::needsVr(session->placements()); }
  std::vector<view::Placement> rigPlacements() const {
    return rigPlacementsFor(v(), session->placements(), surface());
  }
  /// Where each cell's square sits at rest on its slab: the rig's placement; on a shape,
  /// the seat of its flat sheet, unslid - the sheet `shapeRigPlacements` centres the rig
  /// under (its ranks run the other way from the flat board's, as off the lab).
  std::map<CellId, view::Vec3> home() const {
    std::map<CellId, view::Vec3> out;
    if (!surface()) {
      for (const auto& p : rigPlacements()) out[p.cell] = {p.x, p.y, p.z};
      return out;
    }
    SurfacePose pose;
    pose.formed = 0;
    pose.skin = true;
    pose.onSlab = true;
    for (const auto& seat : PlaySurface::build(v(), pose).seats())
      out[seat.cell] = seat.centre;
    return out;
  }
  void follow(bool animate) {
    (void)rig.follow(lab, rigPlacements(), animate, settings.geometryFormed > 1e-4f, now);
  }
  BoardOptions options(float formed) const {
    BoardOptions o;
    o.labMode = true;
    o.surface = surface();
    o.slabSkin = o.surface;
    o.surfaceFormed = formed;
    o.surfaceSlideU = settings.geometrySlideU + settings.geometryAlignOffset;
    o.surfaceSlideV = settings.geometrySlideV + settings.geometryAlignOffsetV;
    o.surfaceOnSlab = settings.boardOnSlab;
    o.showAdjacent = view::adjacentDrawn(settings.showAdjacent, false, o.surface);
    return o;
  }

  /// One frame. `phase`/`age` as the front end's `RigFrame`: a deploy `age` seconds in, a
  /// stow `age` seconds after its start (its lead first), or rest (a relayout in flight
  /// plays at `now - start`). The shape's morph is gated as `rigFormGate` gates it.
  void frame(RigPhase phase, float age, const std::string& what) {
    follow(phase == RigPhase::Rest);
    if (stacked()) return;  // the slabs park high for a stacked shape: not on a base
    const RigLayout* layout = rig.layoutFor(lab);
    REQUIRE(layout);
    std::optional<RelayoutFrame> relayout;
    std::vector<view::SlabPose> poses;
    float gate = 1;
    const bool formed = surface() && settings.geometryFormed > 1e-4f;
    const float lead = view::stowLead(app::kStowShutdownSeconds, formed);
    if (phase == RigPhase::Deploy) {
      poses = rigPoses(*layout, phase, age, 1);
      gate = view::deployFormGate(age, layout->lastLock, 1);
    } else if (phase == RigPhase::Stow) {
      poses = rigPoses(*layout, phase, age - lead, 1);
      gate = view::stowFormGate(age, 1);
    } else {
      const float since = static_cast<float>(now - rig.start);
      relayout = rig.frame(lab, since, 1);
      if (relayout) {
        poses = relayout->poses;
        layout = &relayout->layout;
      } else {
        poses = rigPoses(*layout, phase, 0, 1);
      }
      if (rig.move)
        gate = view::relayoutFormGate(since, rig.move->lead, rig.move->seconds, 1);
    }
    const float shown = settings.geometryFormed * gate;
    renderer.setOptions(options(shown));
    auto drawn = renderer.buildInstances(session->snapshot(), session->viewConfig(),
                                         &session->seams());
    if (relayout)
      carryRelayout(drawn, *relayout);
    else
      carryBoard(drawn, *layout, poses);
    char at[160];
    std::snprintf(at, sizeof at, "%s: %s, age %.2f, formed %.2f", name.c_str(),
                  what.c_str(), static_cast<double>(age), static_cast<double>(shown));
    // A shape lifted off its slab (formed > 0) is held by the yoke at one point
    // (M25.4); its frame is that hold, checked below, not the slab's face.
    if (!surface() || shown <= 0.0f) {
      const auto off = measure(drawn, *layout, poses, home());
      if (off.measured > 0) worst.take(off.metres, off.degrees, at);
    }
    if (phase == RigPhase::Rest && !relayout)
      checkPicking(drawn, *layout, poses, shown, at);
  }

  /// Picking agrees with the drawn board: on a shape every drawn piece stands on the
  /// seat of the surface the picker builds (`render::surfacePose`, as `poseFrom`), and a
  /// formed skin's hold reaches the drawn sheet; on a flat board the drawn squares are
  /// the session's own placements (what `Session::pick` tests).
  void checkPicking(const InstanceSet& drawn, const RigLayout& layout,
                    const std::vector<view::SlabPose>& poses, float shown,
                    const std::string& at) {
    CAPTURE(at);
    const float tol = kToleranceMetres * kCellsPerMetre * layout.xform.labScale;
    if (!surface()) {
      std::map<CellId, view::Placement> place;
      for (const auto& p : session->placements()) place[p.cell] = p;
      float worstCell = 0;
      for (const auto& i : drawn.instances) {
        const int fx = static_cast<int>(std::lround(i.fxCell));
        if (fx < 2 || fx % 2 != 0) continue;
        const auto it = place.find(static_cast<CellId>(fx / 2 - 1));
        if (it == place.end()) continue;
        worstCell = std::max(worstCell, std::hypot(i.center[0] - it->second.x,
                                                   i.center[1] - it->second.y));
      }
      CHECK(worstCell <= tol);
      return;
    }
    app::Settings picked = settings;
    picked.geometryFormed = shown;
    const PlaySurface surf = PlaySurface::build(v(), surfacePose(picked, v()));
    std::map<CellId, const SurfaceSeat*> seat;
    for (const auto& s : surf.seats()) seat[s.cell] = &s;
    float worstPiece = 0;
    for (const auto& i : drawn.instances) {
      const int fx = static_cast<int>(std::lround(i.fxCell));
      if (fx < 3 || fx % 2 != 1) continue;
      const auto it = seat.find(static_cast<CellId>(fx / 2 - 1));
      if (it == seat.end()) continue;
      const view::Vec3 d =
          view::Vec3{i.center[0], i.center[1], i.center[2]} - it->second->centre;
      const auto off = d - it->second->normal * view::dot(d, it->second->normal);
      worstPiece = std::max(worstPiece, view::length(off));
    }
    CHECK(worstPiece <= tol);
    if (shown > 0.0f && !drawn.surfaceVertices.empty()) {
      const auto hold = skinHold(surf, yokeBoss(layout, poses, 0));
      REQUIRE(hold.points.size() == 3);
      float nearest = 1e9f;
      for (const auto& mv : drawn.surfaceVertices)
        nearest = std::min(
            nearest,
            view::length(view::Vec3{mv.pos[0], mv.pos[1], mv.pos[2]} - hold.points[2]));
      CHECK(nearest <= PlaySurface::kThickness + kHoldDiameter);
    }
  }

  void rest(const std::string& what, int frames = 1) {
    for (int i = 0; i < frames; ++i) frame(RigPhase::Rest, 0, what);
  }
  /// Play a relayout (or nothing) out at 0.25 s steps, then rest.
  void settle(const std::string& what) {
    rest(what);
    for (int i = 0;
         i < 400 && rig.move &&
         now - rig.start < static_cast<double>(rig.move->lead + rig.move->seconds);
         ++i) {
      now += 0.25;
      rest(what + " (moving)");
    }
    now += 1.0;
    rest(what + " (settled)");
  }
  void deploy(const std::string& what) {
    follow(false);
    const float lock = rig.layoutFor(lab)->lastLock;
    for (float t = 0; t <= lock + view::kRigFormSeconds + 0.5f; t += 0.25f)
      frame(RigPhase::Deploy, t, what + " deploy");
    rest(what + " deployed");
  }
  void stow(const std::string& what) {
    follow(false);
    const bool formed = surface() && settings.geometryFormed > 1e-4f;
    const float total = view::stowLead(app::kStowShutdownSeconds, formed) +
                        view::stowTravelSeconds(rig.layoutFor(lab)->slots);
    for (float t = 0; t <= total; t += 0.25f) frame(RigPhase::Stow, t, what + " stow");
  }
  void act(const std::string& line) {
    const auto a = app::parseAction(v(), line);
    REQUIRE(a);
    REQUIRE(session->apply(*a));
  }
  /// The shape's morph stepped as the front end eases it.
  void morph(float to, const std::string& what) {
    const float from = settings.geometryFormed;
    for (int i = 1; i <= 8; ++i) {
      settings.geometryFormed = from + (to - from) * static_cast<float>(i) / 8;
      now += 0.1;
      rest(what);
    }
  }
};

void report(const LabGame& g) {
  std::printf("[base] %-14s worst %.4f mm, %.4f deg over %d frames (%s)\n",
              g.name.c_str(), static_cast<double>(g.worst.metres * 1000),
              static_cast<double>(g.worst.degrees), g.worst.frames,
              g.worst.where.c_str());
}

const VariantSpec& variantNamed(const char* name) {
  static std::vector<std::pair<std::string, VariantSpec*>> cache;
  for (const auto& [n, v] : cache)
    if (n == name) return *v;
  cache.emplace_back(name, new VariantSpec(test::loadVariant(name)));
  return *cache.back().second;
}

constexpr const char* kShapes[] = {"cylinder", "torus", "mobius", "klein"};

}  // namespace

TEST_CASE("the flat sheet lies on its slab whatever the slide (M25.7b)",
          "[render][rig][onbase]") {
  for (const char* name : kShapes) {
    CAPTURE(name);
    const auto& v = variantNamed(name);
    SurfacePose rest;
    rest.formed = 0;
    rest.skin = true;
    rest.onSlab = true;
    const auto home = PlaySurface::build(v, rest);
    REQUIRE_FALSE(home.seats().empty());
    for (const auto& slide : std::vector<std::array<float, 2>>{
             {3, 0}, {0.5f, 0}, {-5, 0}, {11, 0}, {0, 2}, {2.5f, -3}}) {
      CAPTURE(slide[0], slide[1]);
      SurfacePose pose = rest;
      pose.slideU = slide[0];
      pose.slideV = slide[1];
      const auto slid = PlaySurface::build(v, pose);
      REQUIRE(slid.seats().size() == home.seats().size());
      float worst = 0;
      for (std::size_t i = 0; i < home.seats().size(); ++i) {
        REQUIRE(slid.seats()[i].cell == home.seats()[i].cell);
        worst = std::max(worst,
                         view::length(slid.seats()[i].centre - home.seats()[i].centre));
      }
      CHECK(worst <= kToleranceMetres * kCellsPerMetre);
      // Formed, the slide is the player's as ever: the same shape off the slab.
      pose.formed = 1;
      pose.skin = false;
      pose.flex = 1;
      SurfacePose free = pose;
      free.onSlab = false;
      const auto a = PlaySurface::build(v, pose), b = PlaySurface::build(v, free);
      float formedWorst = 0;
      for (std::size_t i = 0; i < a.seats().size(); ++i)
        formedWorst = std::max(formedWorst,
                               view::length(a.seats()[i].centre - b.seats()[i].centre));
      CHECK(formedWorst <= 1e-3f);
    }
    // Off the slab (lab off) a slide still carries the flat sheet along, as it always
    // has - along the axis the board glues (Monteiro's Moebius board has walled files).
    SurfacePose free = rest;
    free.onSlab = false;
    if (v.geom.boundaryKind(0, Side::Max) == BoundaryKind::Periodic &&
        std::string_view(name) != "klein") {  // a Klein bottle takes no file slide (M33)
      free.slideU = 3;
    } else {
      free.slideV = 3;
    }
    const auto moved = PlaySurface::build(v, free);
    float travel = 0.0f;
    for (std::size_t i = 0; i < home.seats().size(); ++i)
      travel = std::max(travel,
                        view::length(moved.seats()[i].centre - home.seats()[i].centre));
    CHECK(travel > 1.0f);
  }
}

TEST_CASE("a Klein bottle's square shift leaves its flat sheet on the slab (M25.7b)",
          "[render][rig][onbase]") {
  const auto& v = variantNamed("klein");
  SurfacePose rest;
  rest.formed = 0;
  rest.skin = true;
  rest.onSlab = true;
  const auto home = PlaySurface::build(v, rest);
  for (const float phase : {0.125f, 0.25f, -0.375f}) {
    CAPTURE(phase);
    SurfacePose pose = rest;
    pose.collapsePhase = phase;
    pose.slideU = 1.5f;
    const auto shifted = PlaySurface::build(v, pose);
    float worst = 0;
    for (std::size_t i = 0; i < home.seats().size(); ++i)
      worst = std::max(
          worst, std::hypot(shifted.seats()[i].centre.x - home.seats()[i].centre.x,
                            shifted.seats()[i].centre.y - home.seats()[i].centre.y));
    CHECK(worst <= kToleranceMetres * kCellsPerMetre);
  }
}

TEST_CASE("the slide winds in with the bend on a slab, and only there",
          "[render][rig][onbase]") {
  CHECK(slabSlideWind(0.0f) == 0.0f);
  CHECK(slabSlideWind(1.0f) == 1.0f);
  CHECK(slabSlideWind(-1.0f) == 0.0f);
  CHECK(slabSlideWind(2.0f) == 1.0f);
  float last = 0;
  for (int i = 1; i <= 100; ++i) {
    const float w = slabSlideWind(static_cast<float>(i) / 100);
    CHECK(w >= last);
    last = w;
  }
  // The pose the picker builds carries the flag from the settings, like the renderer's.
  app::Settings s;
  CHECK_FALSE(surfacePose(s, variantNamed("torus")).onSlab);
  s.boardOnSlab = true;
  CHECK(surfacePose(s, variantNamed("torus")).onSlab);
}

TEST_CASE("every physical board stays on its base through every state (M25.7b)",
          "[render][rig][onbase]") {
  const auto lab = shippedLab();
  int physical = 0;
  for (const auto& name : shippedVariants()) {
    CAPTURE(name);
    LabGame g(lab, name);
    if (!g.physical() || view::canAddSlabs(g.v())) continue;  // the neural VR: no base
    ++physical;
    const float tol = kToleranceMetres;
    // A new game: deploy, settle.
    g.deploy("new game");
    g.settle("settled");
    // A resize re-frames the camera only.
    g.session->setBoardAspect(0.6f);
    g.rest("resize narrow");
    g.session->setBoardAspect(2.2f);
    g.rest("resize wide");
    // Undo and reset, where the variant reads chess squares.
    if (app::parseAction(g.v(), "click e2") && app::parseAction(g.v(), "click e4")) {
      (void)g.session->apply(*app::parseAction(g.v(), "click e2"));
      (void)g.session->apply(*app::parseAction(g.v(), "click e4"));
      g.rest("a move");
      g.act("undo");
      g.rest("undo");
      g.act("reset");
      g.rest("reset");
    }
    // The tiled view, where the board has glued edges.
    g.settings.showAdjacent = true;
    g.rest("adjacent on");
    g.settings.showAdjacent = false;
    // 2-D / 3-D: the 2-D picture is the implant's, then back on the rig.
    g.session->setFlatView(true);
    g.session->setFlatView(false);
    g.settle("3-D again");
    const auto& dims = g.v().dims;
    if (dims.dims() >= 3) {
      // AXES and INITIAL (M25.2): relayouts, played out.
      const std::string axes =
          "axes " + dims.name(0) + "," + dims.name(dims.dims() - 1) + " vertical";
      g.act(axes);
      if (g.physical()) {
        g.settle("axes");
        g.act("axes initial");
        g.settle("initial");
        // In the implant's space and back: the layout changed while the rig was not
        // following, so it moves when the room returns.
        g.act(axes);
        g.now += 5;
        g.act("axes initial");
        g.act(axes);
        g.settle("back from VR");
        g.act("axes initial");
        g.settle("initial again");
      } else {
        g.act("axes initial");
      }
    }
    if (hasPlaySurface(g.v()) && dims.dims() == 2) {
      // SHAPE on, a slide and the shape-follow's alignment, SHAPE off - and a deploy and
      // a stow of the formed shape, which travel flat (M25.3).
      g.settings.geometryView = true;
      g.settings.geometrySlideU = 3;
      g.settings.geometryAlignOffset = 0.5f;
      g.settings.geometrySlideV = PlaySurface::slidesAlongRanks(g.v()) ? 2.0f : 0.0f;
      g.rest("shape on, flat");
      {
        // The home sheet's centre is the rig's: the slab stands under the sheet.
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (const auto& [c, at] : g.home()) {
          x0 = std::min(x0, at.x);
          x1 = std::max(x1, at.x);
          y0 = std::min(y0, at.y);
          y1 = std::max(y1, at.y);
        }
        const auto rig = view::boundsOf(g.rigPlacements());
        const float metre = kCellsPerMetre * g.rig.layoutFor(lab)->xform.labScale;
        CHECK(std::hypot((x0 + x1) * .5f - rig.centerX(),
                         (y0 + y1) * .5f - rig.centerY()) <= tol * metre);
      }
      g.morph(1, "shape forming");
      g.settle("shape formed");
      g.stow("shape");
      g.deploy("shape");
      g.settle("shape redeployed");
      g.settings.geometryView = false;
      g.morph(0, "shape unforming");
      g.settings.geometryFormed = 0;
      g.settle("shape off");
      g.settings.geometrySlideU = g.settings.geometrySlideV = 0;
      g.settings.geometryAlignOffset = 0;
    }
    g.stow("leaving");
    report(g);
    CAPTURE(g.worst.where);
    CHECK(g.worst.metres <= tol);
    CHECK(g.worst.degrees <= kToleranceDegrees);
    CHECK(g.worst.frames > 0);
  }
  CHECK(physical >= 8);
}

#endif
