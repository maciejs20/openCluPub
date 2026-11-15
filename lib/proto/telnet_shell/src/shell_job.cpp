// Steps of the long outputs of the port 24 shell (see shell_job.h): dispatch of one step to the command that owns
// the job, and the abort of a closed session.  Pure logic, tested natively (test_telnet_shell).

#include "shell_job.h"

#include "shell_bus_commands.h"
#include "shell_commands.h"
#include "shell_file_commands.h"
#include "shell_file_write_commands.h"
#include "shell_info_commands.h"

namespace telnetshell
{

// A job runs while its kind is not None.
bool job_active(const Context &ctx)
{
  return ctx.job.kind != JobKind::None;
}

// One step of the running job; a job without a data source ends at once.
void job_step(Context &ctx)
{
  if (ctx.data == nullptr)
  {
    ctx.job.kind = JobKind::None;
    return;
  }
  switch (ctx.job.kind)
  {
  case JobKind::Read:
  case JobKind::Pack:
    stream_step(ctx);
    break;
  case JobKind::Hexdump:
    hexdump_step(ctx);
    break;
  case JobKind::Dir:
    dir_step(ctx);
    break;
  case JobKind::Lsmod:
    lsmod_step(ctx);
    break;
  case JobKind::Copy:
    copy_step(ctx);
    break;
  case JobKind::Bind:
    bind_step(ctx);
    break;
  case JobKind::TfbusVer:
    tfbus_ver_step(ctx);
    break;
  case JobKind::Update:
    update_step(ctx);
    break;

  case JobKind::None:
    break;
  }
}

// The file jobs hold an open file of the data source; it is closed with the job, and an unfinished copy drops its
// temporary file.  A binding goes on without the session (the CLU DHCP client also keeps running).
void job_abort(Context &ctx)
{
  const JobKind kind = ctx.job.kind;
  if (kind == JobKind::Copy && ctx.data != nullptr)
  {
    ctx.data->copy_abort();
  }
  const bool file =
      kind == JobKind::Read || kind == JobKind::Pack || kind == JobKind::Hexdump || kind == JobKind::Update;
  if (file && ctx.data != nullptr)
  {
    ctx.data->close_file();
  }
  ctx.job.kind = JobKind::None;
}

} // namespace telnetshell
