#pragma once

// a:\\CLOUD-PUBLIC.CRT – stały samopodpisany certyfikat (P-13).
// Wołać z zadania grenton przy odczycie TFTP.

#include <cstddef>
#include <cstdint>

namespace grenton
{

bool copy_cloud_public_crt(uint8_t *dst, size_t cap, size_t &size);

} // namespace grenton
