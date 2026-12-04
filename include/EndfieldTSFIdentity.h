#pragma once

#include <guiddef.h>

// This identity belongs to EndfieldIME, not the upstream Weasel TSF service.
// Setup and the DLL must use the same GUIDs in every architecture.
inline constexpr GUID c_clsidTextService = {
    0x55599a79,
    0x962e,
    0x4cf5,
    {0x88, 0xa9, 0xd4, 0xcb, 0xeb, 0x08, 0xc8, 0xd3}};
inline constexpr GUID c_guidProfile = {
    0x16f735fd,
    0x36da,
    0x4053,
    {0x9f, 0x4c, 0xe7, 0x01, 0x38, 0xe3, 0xd1, 0x7c}};
