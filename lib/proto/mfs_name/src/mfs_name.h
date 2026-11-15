#pragma once

// MFS long file name rule of the CLU file system (MFS_is_valid_lfn).  On the CLU both the TFTP server and the port 24
// shell go through MFS, so the panel checks names of both with this one rule.  Pure function, any thread.

namespace mfs
{

// True for a character MFS accepts in a long file name: any byte >= 0x20 except 0x7f and " * / : < > ? \ |.
bool lfn_char(char c);

} // namespace mfs
