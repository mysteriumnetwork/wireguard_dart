// Enough of Flutter's header for utils.h to compile without the engine.
#pragma once
#include <map>
namespace flutter {
class EncodableValue {};
using EncodableMap = std::map<EncodableValue, EncodableValue>;
}  // namespace flutter
