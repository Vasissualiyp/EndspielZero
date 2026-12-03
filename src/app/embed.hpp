// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "position/position.hpp"
#include "variant/variant.hpp"

namespace cb::app {

/// Carry a position from one variant onto another's board (M13.9 part F). Every piece on
/// `from` is placed on `to` at the same coordinate on every axis the two variants share,
/// matched **by axis name** rather than by index - a variant that declares its axes in a
/// different order, or adds a new one in the middle, still lines up - and every axis only
/// `to` declares is fixed at 0, so the rest of that new axis starts empty ("embed on one
/// slice"). Piece types are matched by name too, for the same reason: a `PieceTypeId` is
/// only an index into its own variant's table, so a raw copy would turn one variant's
/// pawn into another's knight. A piece type `to` does not declare is omitted - see the
/// precondition below.
///
/// **Shrinking axes.** A shared axis keeps its coordinate, so no two source cells ever
/// land on the same target cell; a piece whose coordinate lies beyond the target's extent
/// on some axis (rank 12 of Monteiro's 8x14 Klein bottle carried onto the 8x8x4 torus) has
/// no cell there and is omitted, like a piece type the target does not declare.
///
/// **Piece-set precondition.** For the embedding to be lossless, `to` must declare every
/// piece type present in `from`. The sequence's 4-D target (`hyper4_8x8`) declares the
/// full standard set so its beat carries everything. The side to move carries forward
/// unchanged.
[[nodiscard]] Position embedOnto(const Position& from, const VariantSpec& fromVariant,
                                 const VariantSpec& toVariant);

}  // namespace cb::app
