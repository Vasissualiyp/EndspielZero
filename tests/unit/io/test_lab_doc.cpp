// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include "io/lab_doc.hpp"
using namespace cb;
namespace {
const std::string minimal = R"(version = 1
[anchors]
"gantry.centre" = [0, 0.6, 1.05]
[[part]]
name = "bench"
mesh = "box"
pos = [1, 2, 3]
size = [1, 1, 1]
[[station]]
name = "menu"
target = [0, 1, 2]
distance = 2
yaw = 12
pitch = 14
fov = 50
)";
}
TEST_CASE("lab document fields and defaults", "[unit][io][lab]") {
  auto d = io::parseLabDoc(minimal, "lab.toml");
  REQUIRE(d.has_value());
  REQUIRE(d->parts.size() == 1);
  CHECK(d->parts[0].name == "bench");
  CHECK(d->parts[0].mesh == io::LabMesh::Box);
  CHECK(d->parts[0].pos == std::array<float, 3>{1, 2, 3});
  CHECK(d->parts[0].size == std::array<float, 3>{1, 1, 1});
  CHECK(d->parts[0].rot == std::array<float, 3>{0, 0, 0});
  CHECK(d->parts[0].material == io::LabMaterial::Matte);
  CHECK(d->parts[0].group == "room");
  CHECK(d->parts[0].ao == 0);
  CHECK(d->parts[0].color.r == view::Rgba::hex(0x808080).r);
  REQUIRE(d->anchor("gantry.centre").has_value());
  CHECK(d->station("menu")->distance == 2);
  CHECK(d->station("absent") == nullptr);
}
TEST_CASE("lab document preserves authored transforms materials and linear colours",
          "[unit][io][lab]") {
  auto text = minimal;
  text.insert(text.find("[[station]]"),
              "rot = [90, -8, 20]\nmaterial = \"metal\"\ncolor = [0.1, 0.2, 0.3]\n"
              "ao = 0.4\ngroup = \"bench\"\n");
  const auto d = io::parseLabDoc(text, "authored.toml");
  REQUIRE(d.has_value());
  const auto& p = d->parts.front();
  CHECK(p.rot == std::array<float, 3>{90, -8, 20});
  CHECK(p.material == io::LabMaterial::Metal);
  CHECK(p.color.array() == std::array<float, 4>{.1f, .2f, .3f, 1});
  CHECK(p.ao == .4f);
  CHECK(p.group == "bench");
}
TEST_CASE("lab document diagnoses authoring errors", "[unit][io][lab]") {
  for (const auto& [from, to] : std::vector<std::pair<std::string, std::string>>{
           {"version = 1", "version = 2"},
           {"mesh = \"box\"", "mesh = \"blob\""},  // M32 made "sphere" a real shape
           {"mesh = \"box\"", "mesh = \"file:missing.obj\""},
           {"size = [1, 1, 1]", "size = [1, 0, 1]"},
           {"pos = [1, 2, 3]", "colour = [1, 2, 3]"},
           {"fov = 50", "fov = 5"},
           {"pitch = 14", "pitch = 90"},
           {"distance = 2", "distance = nan"},
           {"size = [1, 1, 1]", "size = [1, 1, 1]\nao = 2"},
           {"pos = [1, 2, 3]", "rot = [0, 0, 0]"},
           {"[[station]]",
            "[[part]]\nname = \"bench\"\nmesh = \"box\"\npos = [0,0,0]\nsize = "
            "[1,1,1]\n[[station]]"}}) {
    auto text = minimal;
    text.replace(text.find(from), from.size(), to);
    CAPTURE(to);
    const auto d = io::parseLabDoc(text, "bad.toml");
    REQUIRE_FALSE(d.has_value());
    CHECK(d.error().line > 0);
    const auto name =
        from == "version = 1"                                                  ? "version"
        : from == "fov = 50" || from == "pitch = 14" || from == "distance = 2" ? "menu"
                                                                               : "bench";
    CHECK(d.error().message.find(name) != std::string::npos);
  }
  auto text = minimal;
  text.replace(text.find("mesh = \"box\""), 12,
               "mesh = \"file:missing.obj\"\nfallback = \"box\"");
  auto fallback = io::parseLabDoc(text, "lab.toml");
  REQUIRE(fallback.has_value());
  CHECK(fallback->parts[0].mesh == io::LabMesh::Box);
}
TEST_CASE("M32: the kit's round shapes - sphere, taper and torus - parse, and are fallbacks too",
          "[unit][io][lab][robot][m32]") {
  for (const auto& [name, mesh] : std::vector<std::pair<std::string, io::LabMesh>>{
           {"sphere", io::LabMesh::Sphere}, {"taper", io::LabMesh::Taper}, {"torus", io::LabMesh::Torus}}) {
    auto text = minimal;
    text.replace(text.find("mesh = \"box\""), 12, "mesh = \"" + name + "\"");
    CAPTURE(name);
    const auto d = io::parseLabDoc(text, "round.toml");
    REQUIRE(d.has_value());
    CHECK(d->parts[0].mesh == mesh);
    auto fb = minimal;
    fb.replace(fb.find("mesh = \"box\""), 12, "mesh = \"file:missing.obj\"\nfallback = \"" + name + "\"");
    const auto f = io::parseLabDoc(fb, "round.toml");
    REQUIRE(f.has_value());
    CHECK(f->parts[0].mesh == mesh);
  }
  // The slab stays the batch after the kit's shapes (lab_scene indexes batches by the enum).
  CHECK(static_cast<int>(io::LabMesh::Slab) == static_cast<int>(io::LabMesh::Torus) + 1);
}
TEST_CASE("M32: the shipped lab holds the finer robot's templates", "[unit][io][lab][robot][m32]") {
  const auto d = io::loadLabDoc(std::filesystem::path(CB_SOURCE_DIR) / "assets/lab/lab.toml");
  REQUIRE(d);
  const auto part = [&](std::string_view name) -> const io::LabPart& {
    const auto it = std::find_if(d->parts.begin(), d->parts.end(),
                                 [&](const io::LabPart& p) { return p.name == name; });
    REQUIRE(it != d->parts.end());
    return *it;
  };
  // Round where a machine is round: fillet balls and the wrist ball, a tapered upper arm and
  // pedestal, round-shouldered tyres; every one a template the robot's drawing copies.
  CHECK(part("rig.robot.ball").mesh == io::LabMesh::Sphere);
  CHECK(part("rig.robot.arm").mesh == io::LabMesh::Taper);
  CHECK(part("rig.robot.pedestal").mesh == io::LabMesh::Taper);
  CHECK(part("rig.robot.tyre.ring").mesh == io::LabMesh::Torus);
  CHECK(part("rig.robot.ring").mesh == io::LabMesh::Torus);
  CHECK(part("rig.robot.cap").mesh == io::LabMesh::Sphere);
  CHECK(part("rig.robot.knot").mesh == io::LabMesh::Cylinder);  // a hose ferrule
  // The rest of the finer model: a bumper skirt, panel seams and fenders on the chassis, a
  // bolt heads at each wheel, actuator housings and caps at the joints, hoses
  // along the arm, a sensor head with a lens and an eye, fingers with rubber pads and a lamp
  // on the gripper. Rubber and hoses are matte, housings and fingers metal, lamps glow.
  for (const auto* name : {"rig.robot.skirt", "rig.robot.bumper", "rig.robot.seam", "rig.robot.fender",
                           "rig.robot.bolt", "rig.robot.motor", "rig.robot.joint.cap",
                           "rig.robot.cable", "rig.robot.head", "rig.robot.lens", "rig.robot.eye",
                           "rig.robot.finger", "rig.robot.pad", "rig.robot.lamp", "rig.robot.lamp.held",
                           "rig.robot.flange"}) {
    CAPTURE(name);
    const auto& p = part(name);
    CHECK(p.group == "template");
    CHECK(p.mesh != io::LabMesh::Box);
  }
  for (const auto* name : {"rig.robot.skirt", "rig.robot.pad", "rig.robot.cable", "rig.robot.tyre.ring"})
    CHECK(part(name).material == io::LabMaterial::Matte);
  for (const auto* name : {"rig.robot.motor", "rig.robot.finger", "rig.robot.fender", "rig.robot.ball"})
    CHECK(part(name).material == io::LabMaterial::Metal);
  for (const auto* name : {"rig.robot.eye", "rig.robot.lamp", "rig.robot.lamp.held"})
    CHECK(part(name).material == io::LabMaterial::Glow);
  // The lamp's two states are two colours, and the eye is the strip's working colour.
  CHECK(part("rig.robot.lamp").color.array() != part("rig.robot.lamp.held").color.array());
  CHECK(part("rig.robot.eye").color.array() == part("rig.robot.led").color.array());
  // The footprint and the pad did not move: the chassis template and the dock are as M26.8 left them.
  CHECK(part("rig.robot.chassis").size[0] == Catch::Approx(.60f));
  CHECK(part("rig.robot.chassis").size[1] == Catch::Approx(.34f));
  CHECK(part("dock.pad").pos[0] == Catch::Approx(2.06f));
  CHECK(part("dock.pad").pos[1] == Catch::Approx(1.1f));
}
TEST_CASE("lab colours use the theme's hex convention", "[unit][io][lab]") {
  for (const auto hex : {"#808080", "#FF0000"}) {
    auto d = io::parseLabDoc(minimal + "\n", "lab.toml");
    auto text = minimal;
    text.insert(text.find("[[station]]"), std::string("color = \"") + hex + "\"\n");
    d = io::parseLabDoc(text, "lab.toml");
    REQUIRE(d.has_value());
    CHECK(d->parts[0].color.r ==
          (std::string(hex) == "#FF0000" ? 1.0f : view::Rgba::hex(0x808080).r));
  }
}
TEST_CASE("the shipped lab has all stations and anchors", "[unit][io][lab]") {
  const auto d =
      io::loadLabDoc(std::filesystem::path(CB_SOURCE_DIR) / "assets/lab/lab.toml");
  REQUIRE(d.has_value());
  for (auto n : {"menu", "library", "watch", "tutorial", "settings", "quit"})
    CHECK(d->station(n));
  for (auto n : {"gantry.centre", "projector.lens", "magazine.front", "door.centre"})
    CHECK(d->anchor(n).has_value());
}

TEST_CASE("the shipped lab uses the authored OBJ assemblies at their base origins",
          "[unit][io][lab]") {
  const auto d =
      io::loadLabDoc(std::filesystem::path(CB_SOURCE_DIR) / "assets/lab/lab.toml");
  REQUIRE(d.has_value());
  const auto part = [&](std::string_view name) -> const io::LabPart& {
    const auto it = std::find_if(d->parts.begin(), d->parts.end(),
                                 [&](const auto& p) { return p.name == name; });
    REQUIRE(it != d->parts.end());
    return *it;
  };
  struct Model {
    const char* name;
    const char* file;
    io::LabMaterial material;
  };
  for (const auto& model :
       {Model{"projector.body", "projector_body.obj", io::LabMaterial::Matte},
        Model{"projector.lens", "projector_lens.obj", io::LabMaterial::Glass},
        Model{"projector.leds", "projector_leds.obj", io::LabMaterial::Glow},
        Model{"lamp.body", "lamp.obj", io::LabMaterial::Metal},
        Model{"lamp.head.emitter", "lamp_head_emitter.obj", io::LabMaterial::Glow},
        Model{"magazine.frame", "magazine.obj", io::LabMaterial::Metal},
        Model{"magazine.bayleds", "magazine_leds.obj", io::LabMaterial::Glow},
        Model{"door.panel", "door_roller.obj", io::LabMaterial::Metal},
        Model{"screen.old", "bench_monitor.obj", io::LabMaterial::Matte},
        Model{"tools.mug", "clutter_mug.obj", io::LabMaterial::Matte},
        Model{"tools.toolbox", "clutter_toolbox.obj", io::LabMaterial::Matte},
        Model{"tools.spool", "clutter_spool.obj", io::LabMaterial::Matte},
        Model{"tools.multimeter", "clutter_multimeter.obj", io::LabMaterial::Matte}}) {
    CAPTURE(model.name);
    const auto& p = part(model.name);
    CHECK(p.mesh == io::LabMesh::File);
    CHECK(p.file.filename() == model.file);
    CHECK(p.material == model.material);
    CHECK(p.size == std::array<float, 3>{1, 1, 1});
    CHECK(p.rot == std::array<float, 3>{0, 0, 0});
  }
  const auto& body = part("projector.body");
  CHECK(part("projector.lens").pos == body.pos);
  CHECK(part("projector.leds").pos == body.pos);
  REQUIRE(d->anchor("projector.lens").has_value());
  const auto lens = *d->anchor("projector.lens");
  CHECK(lens == std::array<float, 3>{-.6f, 2.62f, 1.015f});
  CHECK(body.pos[2] + .075f == Catch::Approx(lens[2]));
  const auto& pad = part("projector.base");
  CHECK(pad.pos[2] + pad.size[2] / 2 == Catch::Approx(body.pos[2]));
  const auto& bench = part("bench.top");
  const auto top = bench.pos[2] + bench.size[2] / 2;
  CHECK(pad.pos[2] - pad.size[2] / 2 == Catch::Approx(top));
  for (auto name : {"lamp.body", "screen.old", "tools.mug", "tools.toolbox",
                    "tools.spool", "tools.multimeter"}) {
    CAPTURE(name);
    CHECK(part(name).pos[2] == Catch::Approx(top));
  }
  CHECK(part("lamp.body").pos == part("lamp.head.emitter").pos);
  CHECK(part("magazine.frame").pos == part("magazine.bayleds").pos);
  CHECK(part("magazine.frame").pos[0] == Catch::Approx(2.5f));
  CHECK(part("door.panel").pos[2] == 0);
  // M26.8: the robot's templates - a bevelled chassis, round tyres and hubs, round links
  // and joint housings, bevelled gripper plates and jaws, a glowing status strip.
  const auto& chassis = part("rig.robot.chassis");
  CHECK(chassis.mesh == io::LabMesh::Bevel);
  const auto& tyre = part("rig.robot.tyre");
  CHECK(tyre.mesh == io::LabMesh::Cylinder);
  CHECK(tyre.size[0] == Catch::Approx(.13f));
  CHECK(part("rig.robot.mark").mesh == io::LabMesh::Bevel);
  CHECK(part("rig.robot.link").mesh == io::LabMesh::Cylinder);
  CHECK(part("rig.robot.joint").mesh == io::LabMesh::Cylinder);
  CHECK(part("rig.robot.jaw").mesh == io::LabMesh::Bevel);
  CHECK(part("rig.robot.led").material == io::LabMaterial::Glow);
  CHECK(part("rig.robot.led.standby").material == io::LabMaterial::Glow);
  // The dock the robot sleeps on, and the handle on every parked slab.
  CHECK(part("dock.pad").pos[0] == Catch::Approx(d->deploy->robotDock[0]));
  CHECK(part("dock.pad").pos[1] == Catch::Approx(d->deploy->robotDock[1]));
  for (int slot = 0; slot < 8; ++slot)
    CHECK(part("magazine.slab." + std::to_string(slot) + ".tab").rot == part("magazine.slab." + std::to_string(slot)).rot);
  CHECK(part("rig.yoke").mesh == io::LabMesh::Cylinder);
  for (const auto& p : d->parts) {
    CHECK_FALSE(p.name.starts_with("door.slats."));
    CHECK_FALSE(p.name.starts_with("projector.leds."));
    CHECK_FALSE(p.name.starts_with("magazine.bayleds."));
    CHECK_FALSE(p.name.starts_with("magazine.frame."));
  }
}

TEST_CASE("lab file parts resolve beside the document and diagnose broken OBJ",
          "[unit][io][lab]") {
  const auto dir = std::filesystem::path(CB_BINARY_DIR) / "lab-io-fixture";
  std::filesystem::create_directories(dir / "models");
  const auto file = dir / "models" / "part.obj";
  {
    std::ofstream out(file);
    out << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
  }
  auto text = minimal;
  text.replace(text.find("mesh = \"box\""), 12, "mesh = \"file:models/part.obj\"");
  const auto d = io::parseLabDoc(text, (dir / "lab.toml").string());
  REQUIRE(d.has_value());
  CHECK(d->parts[0].mesh == io::LabMesh::File);
  CHECK(d->parts[0].file == std::filesystem::absolute(file));
  {
    std::ofstream out(file);
    out << "# broken\nunsupported 0\n";
  }
  const auto bad = io::parseLabDoc(text, (dir / "lab.toml").string());
  REQUIRE_FALSE(bad.has_value());
  CHECK(bad.error().message.find("bench") != std::string::npos);
  CHECK(bad.error().message.find("part.obj") != std::string::npos);
  CHECK(bad.error().message.find("line 2") != std::string::npos);
  std::filesystem::remove_all(dir);
}

TEST_CASE("lab point and spot lights parse with validated metre fields",
          "[unit][io][lab][light]") {
  const std::string point = R"(
[[light]]
name = "ceiling"
kind = "point"
pos = [0, 0.3, 2.62]
color = "#C8D2E6"
intensity = 0.35
radius = 6
)";
  const std::string spot = R"(
[[light]]
name = "lamp"
kind = "spot"
pos = [0.7, 2.6, 1.45]
dir = [0, 0.1, -1]
cone = 35
soft = 12
color = [1, 0.5, 0.2]
intensity = 1.2
radius = 2
group = "machine"
)";
  auto d = io::parseLabDoc(minimal + point + spot, "lights.toml");
  REQUIRE(d.has_value());
  REQUIRE(d->lights.size() == 2);
  CHECK(d->lights[0].kind == io::LabLight::Kind::Point);
  CHECK(d->lights[0].pos == std::array<float, 3>{0, .3f, 2.62f});
  CHECK(d->lights[0].color.r == Catch::Approx(.5775805f));
  CHECK(d->lights[0].intensity == .35f);
  CHECK(d->lights[0].radius == 6);
  CHECK(d->lights[0].group == "room");
  CHECK(d->lights[1].kind == io::LabLight::Kind::Spot);
  CHECK(d->lights[1].dir == std::array<float, 3>{0, .1f, -1});
  CHECK(d->lights[1].cone == 35);
  CHECK(d->lights[1].soft == 12);
  CHECK(d->lights[1].color.g == .5f);
  CHECK(d->lights[1].group == "machine");
  for (const auto& [from, to] : std::vector<std::pair<std::string, std::string>>{
           {"radius = 2", "radius = 0"},
           {"intensity = 1.2", "intensity = -1"},
           {"dir = [0, 0.1, -1]", ""},
           {"dir = [0, 0.1, -1]", "dir = [0,0,0]"},
           {"cone = 35", "cone = 0"},
           {"cone = 35", "cone = 90"},
           {"soft = 12", "soft = -1"},
           {"soft = 12", "soft = 46"},
           {"group = \"machine\"", "group = \"invalid\""},
           {"kind = \"spot\"", "kind = \"invalid\""}}) {
    auto bad = spot;
    bad.replace(bad.find(from), from.size(), to);
    const auto result = io::parseLabDoc(minimal + bad, "bad-light.toml");
    CAPTURE(to);
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().line > 0);
  }
  CHECK_FALSE(io::parseLabDoc(minimal + spot + spot, "duplicate.toml"));
  auto nine = minimal;
  for (int i = 0; i < 9; ++i) {
    auto next = point;
    next.replace(next.find("ceiling"), 7, "light" + std::to_string(i));
    nine += next;
  }
  const auto invalid = io::parseLabDoc(nine, "nine.toml");
  REQUIRE_FALSE(invalid);
  CHECK(invalid.error().line > 0);
}
TEST_CASE("the shipped lab has five to eight practical lights",
          "[unit][io][lab][light]") {
  const auto d =
      io::loadLabDoc(std::filesystem::path(CB_SOURCE_DIR) / "assets/lab/lab.toml");
  REQUIRE(d);
  CHECK(d->lights.size() >= 5);
  CHECK(d->lights.size() <= 8);
}

TEST_CASE("light hex colours decode sRGB while linear triples pass through",
          "[unit][io][lab][light]") {
  const auto d = io::parseLabDoc(R"(version=1
[[light]]
name="hex"
kind="point"
pos=[0,0,0]
radius=1
color="#808008"
[[light]]
name="linear"
kind="point"
pos=[0,0,0]
radius=1
color=[0.5,0.25,0.1]
)",
                                 "colour.toml");
  REQUIRE(d);
  CHECK(d->lights[0].color.r == Catch::Approx(.2158605f));
  CHECK(d->lights[0].color.b == Catch::Approx(.002428216f));
  CHECK(d->lights[1].color.r == .5f);
  CHECK(d->lights[1].color.g == .25f);
}

TEST_CASE("lab focus is optional free text", "[unit][io][rig]") {
  auto text = minimal;
  auto d = io::parseLabDoc(text, "lab.toml");
  REQUIRE(d);
  CHECK(d->parts[0].focus.empty());
  text.insert(text.find("[[station]]"), "focus = \"any object\"\n");
  d = io::parseLabDoc(text, "lab.toml");
  REQUIRE(d);
  CHECK(d->parts[0].focus == "any object");
}

TEST_CASE("lab gaze targets validate keys weights and anchor references",
          "[unit][io][living]") {
  const std::string text = R"(version=1
[anchors]
lens=[0,1,2]
[[gaze]]
key="hologram"
weight=0.4
[[gaze]]
key="lamp"
at=[1,2,3]
weight=0.1
[[gaze]]
key="projector"
at="lens"
weight=0.1
)";
  auto doc = io::parseLabDoc(text, "gaze.toml");
  REQUIRE(doc);
  REQUIRE(doc->gaze.size() == 3);
  CHECK(doc->gaze[0].key == "hologram");
  CHECK(doc->gaze[1].at == std::array<float, 3>{1, 2, 3});
  CHECK(doc->gaze[2].at == std::array<float, 3>{0, 1, 2});
  for (const auto& [from, to] : std::vector<std::pair<std::string, std::string>>{
           {"key=\"lamp\"", ""},
           {"weight=0.4", "weight=-1"},
           {"at=\"lens\"", "at=\"missing\""},
           {"key=\"lamp\"", "key=\"\""},
           {"key=\"lamp\"", "key=\"hologram\""}}) {
    auto bad = text;
    bad.replace(bad.find(from), from.size(), to);
    const auto result = io::parseLabDoc(bad, "bad-gaze.toml");
    CAPTURE(to);
    REQUIRE_FALSE(result);
    CHECK(result.error().line > 0);
  }
}

namespace {
const std::string deployTable = R"(
[deploy]
min = [-1.45, -0.40, 0.45]
max = [ 1.45,  1.60, 2.05]
rail_z = 2.46
mast_edge_gap = 0.06
yoke_drop = 0.035
floor_z = 0.0
slab_bay = "magazine.slab"
)";
}

TEST_CASE("the deploy table parses into metres (M24.5)", "[unit][io][lab][rig]") {
  auto plain = io::parseLabDoc(minimal, "lab.toml");
  REQUIRE(plain);
  CHECK_FALSE(plain->deploy.has_value());
  auto d = io::parseLabDoc(minimal + deployTable, "lab.toml");
  REQUIRE(d);
  REQUIRE(d->deploy.has_value());
  CHECK(d->deploy->min == std::array<float, 3>{-1.45f, -.40f, .45f});
  CHECK(d->deploy->max == std::array<float, 3>{1.45f, 1.60f, 2.05f});
  CHECK(d->deploy->railZ == 2.46f);
  CHECK(d->deploy->mastEdgeGap == .06f);
  CHECK(d->deploy->yokeDrop == .035f);
  CHECK(d->deploy->floorZ == 0.0f);
  CHECK(d->deploy->slabBay == "magazine.slab");
}

TEST_CASE("a lab document keeps gaze targets and the deployment volume together",
          "[unit][io][lab][rig][living]") {
  const auto doc = io::parseLabDoc(minimal + deployTable + R"(
[[gaze]]
key = "rack"
at = "gantry.centre"
weight = 0.15
[[gaze]]
key = "wallholo"
weight = 0.35
)",
                                   "combined-lab.toml");
  REQUIRE(doc);
  REQUIRE(doc->deploy);
  CHECK(doc->deploy->slabBay == "magazine.slab");
  REQUIRE(doc->gaze.size() == 2);
  CHECK(doc->gaze[0].at == *doc->anchor("gantry.centre"));
  CHECK(doc->gaze[1].key == "wallholo");
  REQUIRE(doc->station("menu"));
  CHECK(doc->station("menu")->distance == 2);
}

TEST_CASE("the deploy table diagnoses its errors", "[unit][io][lab][rig]") {
  for (const auto& [from, to] : std::vector<std::pair<std::string, std::string>>{
           {"min = [-1.45, -0.40, 0.45]", "min = [-1.45, 1.60, 0.45]"},
           {"max = [ 1.45,  1.60, 2.05]", "max = [ -1.50,  1.60, 2.05]"},
           {"rail_z = 2.46", "rail_z = 2.05"},
           {"rail_z = 2.46", "rail = 2.46"},
           {"min = [-1.45, -0.40, 0.45]", "min = [-1.45, 0.70, 0.45]"},
           {"max = [ 1.45,  1.60, 2.05]", "max = [ 1.45,  1.60, 1.00]\nrail_z = 3"},
           {"mast_edge_gap = 0.06", "mast_edge_gap = -0.06"}}) {
    auto table = deployTable;
    table.replace(table.find(from), from.size(), to);
    if (to.find("rail_z = 3") != std::string::npos)
      table.replace(table.find("rail_z = 2.46"), 13, "");
    CAPTURE(to);
    const auto d = io::parseLabDoc(minimal + table, "bad.toml");
    REQUIRE_FALSE(d.has_value());
    CHECK(d.error().message.find("deploy") != std::string::npos);
  }
}

TEST_CASE("the shipped lab has a deploy volume around gantry.centre",
          "[unit][io][lab][rig]") {
  const auto d =
      io::loadLabDoc(std::filesystem::path(CB_SOURCE_DIR) / "assets/lab/lab.toml");
  REQUIRE(d);
  REQUIRE(d->deploy.has_value());
  const auto c = *d->anchor("gantry.centre");
  for (std::size_t a = 0; a < 3; ++a) {
    CHECK(d->deploy->min[a] <= c[a]);
    CHECK(c[a] <= d->deploy->max[a]);
  }
  CHECK(d->deploy->railZ > d->deploy->max[2]);
  // The robot templates and the rig hardware the deploy copies (M24.5 Step 1.2, M26.8).
  for (const auto* name : {"rig.robot.chassis", "rig.robot.tyre", "rig.robot.link",
                           "rig.robot.jaw", "rig.robot.tab", "rig.yoke",
                           "rig.slab.back", "rig.clamp.glow", "magazine.slab.0"}) {
    CAPTURE(name);
    CHECK(std::any_of(d->parts.begin(), d->parts.end(),
                      [&](const io::LabPart& p) { return p.name == name; }));
  }
}
