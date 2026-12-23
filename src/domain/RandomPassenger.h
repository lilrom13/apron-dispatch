#pragma once

#include "Models.h"

class QRandomGenerator;

namespace apron {

// A made-up passenger with papers, bags and wishes, not named as one of the others.
Passenger randomPassenger(const QList<Passenger>& already, QRandomGenerator& random);

} // namespace apron
