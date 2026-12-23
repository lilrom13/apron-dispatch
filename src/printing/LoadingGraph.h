#pragma once

#include "domain/WeightBalance.h"

#include <QImage>

namespace apron {

// The loading graph: the limits of the centre of gravity at every weight as an area, and in it the way from the ramp to
// the landing, with the point without fuel. Without computed points only the limits. Null when fewer than two limits are
// known. Black on white, for paper.
QImage loadingGraph(const WeightBalanceResult& wb, const QSize& size, double scale);

} // namespace apron
