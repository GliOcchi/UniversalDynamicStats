#pragma once
#include "Reader.hpp"
#include "TargetSDK.hpp"
#include <cwchar>

namespace uds {
constexpr uint64_t unusableFlags = 0x2000000200018200ULL;
// Read-only access to the game's object and name tables.
struct View {
    const TArray<UObject*>& objects;
    const SFXNameEntry* const* pools;

    bool live(const UObject* object, bool allowDefault = false) const {
        const auto flags = allowDefault ? unusableFlags & ~0x200ULL : unusableFlags;
        if (!object || (object->ObjectFlags & flags)) return false;
        const int index = object->ObjectInternalInteger;
        return index >= 0 && static_cast<unsigned>(index) < objects.Count()
            && objects.GetData()[index] == object;
    }

    bool name(const UObject* obj, Name& result) const {
        if (!live(obj)) return false;
        return name(obj->Name, result);
    }

    bool name(SFXName key, Name& result) const {
        const auto* pool = reinterpret_cast<const unsigned char*>(pools[key.Chunk]);
        if (!pool || key.Number < 0) return false;
        const auto* entry = reinterpret_cast<const SFXNameEntry*>(pool + key.Offset);
        const size_t len = entry->Index.Length;
        if (!len || len + 1 >= result.size()) return false;
        if (entry->IsUnicode()) {
            std::copy_n(entry->WideName, len, result.data());
        } else {
            for (size_t i = 0; i < len; ++i) result[i] = static_cast<unsigned char>(entry->AnsiName[i]);
        }
        result[len] = 0;
        if (wcsnlen_s(result.data(), len) != len) return false;
        if (key.Number && swprintf_s(result.data()+len, result.size()-len, L"_%d", key.Number-1) < 0) return false;
        return true;
    }

    bool is(const UObject* object, const wchar_t* package, const wchar_t* type, size_t minSize,
            bool allowDefault = false) const {
        if (!live(object, allowDefault) || !live(object->Class) || object->Class->PropertySize < 0
            || static_cast<size_t>(object->Class->PropertySize) < minSize) return false;
        const UField* base = object->Class;
        for (unsigned depth = 0; base && depth < 64; ++depth) {
            Name n{}, owner{};
            if (!name(base, n)) return false;
            if (!wcscmp(n.data(), type) && name(base->Outer, owner)
                && !wcscmp(owner.data(), package)) return true;
            base = base->SuperField;
        }
        return false;
    }
};
}
