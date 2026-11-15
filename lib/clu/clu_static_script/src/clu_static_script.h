#pragma once

// Public header of clu_static_script, the project parser of the static engine of boards without Lua (LITE variant,
// docs/architektura.md "LITE variant", A-100): the Program data (static_program.h) with its two blocks
// (program_layout.h, the name count of name_scan.h), the streaming parsers of om.lua (om_parser.h) and main.lua
// (main_parser.h), the user.lua content check (user_script.h, A-101) and the req:
// body grammar and answers (req_grammar.h, req_answer.h, A-104).  Built only on boards with `kFeatures.lua` off
// (scripts/build/features.py entry `static_engine`) and in the native tests.  Pure logic; see each header for threads.

#include "main_parser.h"
#include "name_scan.h"
#include "om_parser.h"
#include "program_layout.h"
#include "req_answer.h"
#include "req_grammar.h"
#include "static_program.h"
#include "user_script.h"
