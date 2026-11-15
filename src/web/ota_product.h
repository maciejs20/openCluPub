#pragma once

// Product part of the firmware upload (Z-927): the refusal texts and the OTA hooks of web/ota.cpp.  openClu has no
// decision of its own, so both hooks are inline no-ops and leave no code in the image.  Another product supplies this
// header under the same name, with these signatures, inline or defined in its own source file.
//
// Threads: httpd handler of POST /api/ota only.

#include <esp_err.h>
#include <esp_http_server.h>

#include <cstddef>
#include <cstdint>

#include "firmware_marker.h"
#include "web/ota_texts.h"

namespace web
{

// Refusal texts of POST /api/ota: Polish, shown to the user on the page.
inline constexpr OtaTexts kOtaTexts{
    .too_short = "plik za krótki",
    .bad_header = "to nie jest obraz firmware ESP (zły nagłówek)",
    .no_app_desc = "brak opisu aplikacji w obrazie",
    .write_failed = "zapis obrazu do pamięci flash nieudany",
    .corrupt = "uszkodzony obraz (suma kontrolna)",
    .check_failed = "obraz odrzucony przy sprawdzaniu",
    .boot_failed = "nie udało się ustawić nowego obrazu do startu",
    .no_length = "brak Content-Length",
    .no_partition = "brak partycji OTA",
    .too_big = "obraz większy niż slot OTA",
    .busy = "aktualizacja już trwa",
    .no_memory = "brak pamięci",
    .begin_failed = "nie udało się przygotować slotu OTA",
    .no_marker = "obraz nie jest firmware openClu (brak znacznika; ?force=1 aby wymusić)",
};

// Sees every received chunk of `len` bytes of the image at byte `offset`, before it is written to the slot (next to the
// firmware marker reader).  Offset 0 starts a new image, so a hook keeps its scan state without a separate begin hook.
inline void ota_hook_chunk(const std::uint8_t *data, std::size_t len, std::size_t offset)
{
  (void)data;
  (void)len;
  (void)offset;
}

// One decision on a whole written image the board check accepted (`verdict` tells whether it had the firmware marker),
// before the image is finished and made bootable.  Returns true to go on; false after sending the refusal to `req`,
// with the send result in `result`, which leaves the running firmware as it is.  openClu: always go on.
inline bool ota_hook_accept(httpd_req_t *req, fwmarker::Verdict verdict, esp_err_t &result)
{
  (void)req;
  (void)verdict;
  (void)result;
  return true;
}

} // namespace web
