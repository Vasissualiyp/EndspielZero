// SPDX-License-Identifier: GPL-3.0-or-later
//
// M27 review fix 4: the lab's glass is interleaved with the other blended layers (the
// beam, the tiled copies) by distance from the eye. `glassRunEnd` is the rule: the panes
// farther than a layer's nearest instance are drawn under it, a nearer pane over it.
#include <array>

#include <catch2/catch_test_macros.hpp>

#include "render/board_renderer.hpp"

using namespace cb;

TEST_CASE("glass farther than a blended layer is drawn under it, nearer glass over it",
          "[render][m27]") {
  // Squared eye distances, farthest first (the sort `BoardRenderer::draw` applies).
  const std::array<float, 4> panes{9.0f, 4.0f, 2.0f, 1.0f};
  // A beam whose nearest instance is 3 away: the panes at 9 and 4 are behind it.
  CHECK(render::glassRunEnd(panes, 0, 3.0f) == 2);
  // The next flush starts where the last stopped and takes the rest below `limit`.
  CHECK(render::glassRunEnd(panes, 2, 1.5f) == 3);
  // A layer nearer than every pane comes after all of them; one farther than every pane
  // has no pane under it.
  CHECK(render::glassRunEnd(panes, 0, 0.5f) == 4);
  CHECK(render::glassRunEnd(panes, 0, 100.0f) == 0);
  // The final flush (limit -1) takes everything left; an empty list is a no-op.
  CHECK(render::glassRunEnd(panes, 1, -1.0f) == 4);
  CHECK(render::glassRunEnd({}, 0, -1.0f) == 0);
}
