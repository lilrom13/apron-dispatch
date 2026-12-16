#pragma once

namespace apron {

// The name of the program, in one place. The airline flying with it is the user's choice: DispatchSettings.
inline constexpr const char* kAppName = "Apron Dispatch";

// Sent to the public servers the program reads from; they ask programs to say who they are.
inline constexpr const char* kUserAgent = "ApronDispatch/0.1 (desktop flight dispatch for simulators)";

} // namespace apron
