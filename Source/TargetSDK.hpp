#pragma once

#include <LESDK/_Global.pch.hpp>
#include <format>

// SDK headers reuse type names across games, but their memory layouts differ.
namespace UDS_SDK {
#include <LESDK/Headers.hpp>
}

using namespace UDS_SDK;
