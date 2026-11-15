#pragma once

// Names of the project tree in Object Manager (docs/grenton.md F-45).  OM writes after every IO
// object of om.lua a comment `-- NAME_IO <tree name>=<Lua symbol>` (e.g.
// `-- NAME_IO x100000003_DIN_01=DIN1314`).  This file parses those comments into a table
// symbol -> tree name and names the module elements of a loaded script with it, so the panel shows
// the operator the same names as the OM tree.
//
// Pure logic: no I/O, no allocation (the caller gives the memory, PSRAM first on the panel), callable from
// any task.  The file is parsed as a whole text (parse()) or in chunks (Collector), never needing a copy of the file.

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace grenton::tree_names
{

// Longest Lua symbol (the Vm keeps 23 characters of an object name).
constexpr std::size_t kSymbolMax = 23;
// Longest tree name ("x100000003_PowerSupplyVoltage_01" has 32).
constexpr std::size_t kNameMax = 47;

// One `NAME_IO` comment.
struct Entry
{
  char symbol[kSymbolMax + 1] = {};
  char name[kNameMax + 1] = {};
};

// What parse() found.
struct ParseStats
{
  std::size_t count = 0;      // entries written to the table
  std::size_t lines = 0;      // `-- NAME_IO` lines seen
  std::size_t duplicates = 0; // the same pair again (om.lua repeats its block after the second NAME_CLU)
  std::size_t conflicts = 0;  // a symbol seen before with another name (the first name is kept)
  std::size_t malformed = 0;  // no `=`, an empty side, a space inside or a side too long
  std::size_t overflow = 0;   // valid pairs that did not fit in the table
};

// Longest line the streaming collector keeps (leading spaces are not kept): the prefix `-- NAME_IO `, the longest
// name, `=`, the longest symbol and trailing spaces or CR.  A longer line is not kept: with the prefix it counts as
// malformed (a valid pair is at most 82 characters), any other line is ignored.
constexpr std::size_t kLineMax = 128;

// Streaming parser of the `-- NAME_IO` comments: takes the file in chunks of any size (split anywhere, even inside a
// CRLF) and writes the pairs into the caller's bounded table, so no buffer of the whole file is needed.  The result is
// the same as parse() of the whole text.  A table of nullptr / 0 entries counts every valid pair as overflow
// (entry_bound()).  Not shared between tasks.
class Collector
{
public:
  // Writes at most `cap` entries to `out` (may be nullptr with cap 0).
  Collector(Entry *out, std::size_t cap) : out_(out), cap_(cap) {}

  // Takes the next bytes of the file.
  void feed(std::string_view chunk);

  // Ends the last line (a file without a final LF); call once after the last feed().
  void finish();

  // Counters so far.
  const ParseStats &stats() const { return st_; }

private:
  // Takes one byte of a line (leading spaces skipped, a too long line marked).
  void take(char c);
  // Parses the kept line and starts the next one.
  void end_line();

  Entry *out_;
  std::size_t cap_;
  ParseStats st_{};
  char line_[kLineMax] = {};
  std::size_t len_ = 0;
  bool started_ = false;  // a byte other than a leading space or tab was seen in this line
  bool too_long_ = false; // the line did not fit line_
};

// Parses every line of `om` that starts (after optional spaces) with `-- NAME_IO ` into `out`
// (at most `cap` entries, each symbol once).  Lines end with LF or CRLF.
ParseStats parse(std::string_view om, Entry *out, std::size_t cap);

// Size of the table parse() needs for `om`: the valid `NAME_IO` pairs (a repeated pair counted again, so it is an
// upper bound of the entries), at most `cap`; 0 for a text without pairs.  The caller allocates the table with it.
std::size_t entry_bound(std::string_view om, std::size_t cap);

// Tree name of `symbol` in the first `count` entries, or nullptr.
const char *find(const Entry *table, std::size_t count, std::string_view symbol);

// One module element of a loaded script: Lua class (3 DIN, 4 DOUT, ...), module serial number,
// number within the class (third argument of OBJECT:new) and its Lua symbol.
struct Element
{
  std::uint32_t sn = 0;
  std::uint8_t class_id = 0;
  std::uint8_t number = 0;
  const char *symbol = "";
};

// A module element with its tree name.
struct Named
{
  std::uint32_t sn = 0;
  std::uint8_t class_id = 0;
  std::uint8_t number = 0;
  char name[kNameMax + 1] = {};
};

// Gives element `index` of the caller's source; false = no more elements.
using ElementSource = bool (*)(void *ctx, std::size_t index, Element &out);

// Names every element of `source` whose symbol is in the table (elements without a name are left
// out, an element that comes again is named once) into `out` (at most `cap`).  Returns the number
// written; `skipped` receives the number of named elements that did not fit.
std::size_t name_elements(ElementSource source, void *ctx, const Entry *table, std::size_t count,
                          Named *out, std::size_t cap, std::size_t &skipped);

// Tree name of the element (sn, class_id, number) in the first `count` named elements, or nullptr.
const char *find_named(const Named *named, std::size_t count, std::uint32_t sn, std::uint8_t class_id,
                       std::uint8_t number);

} // namespace grenton::tree_names
