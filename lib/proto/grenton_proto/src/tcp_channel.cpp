// Pure decisions of the Grenton TCP frame channel 2001 and of the QoS link (see tcp_channel.h).

#include "tcp_channel.h"

namespace grenton::proto::tcp
{

// What waits, capped at the CLU recv size.
std::size_t read_size(std::size_t available)
{
  return available < kRecvMax ? available : kRecvMax;
}

// A frame up to the limit (inclusive) takes its block.
bool frame_fits(std::size_t n, std::size_t limit)
{
  return n <= limit;
}

// `len & 0xffff` of the CLU TCP task.
std::size_t frame_length(std::size_t received)
{
  return received & 0xffffu;
}

// First entry not in use.
int free_slot(std::span<const bool> used)
{
  for (std::size_t i = 0; i < used.size(); ++i)
  {
    if (!used[i])
    {
      return static_cast<int>(i);
    }
  }
  return -1;
}

// Incoming clients plus the QoS link below the maximum.
bool connection_free(std::uint8_t incoming, bool qos_link, std::uint8_t max)
{
  return static_cast<unsigned>(incoming) + (qos_link ? 1u : 0u) < max;
}

// Only the req_set_clu_ip bind holds the TCP frames.
bool frames_held(bool set_clu_ip_bind_wait)
{
  return set_clu_ip_bind_wait;
}

// Conn type 3 only.
bool answers_diagnostic_pack(Conn conn)
{
  return conn == Conn::TcpIn;
}

// 0.0.0.0 is never sent to.
bool udp_destination_lost(std::uint32_t ip)
{
  return ip == 0;
}

// TCP only with QoS on and the link up.
RemotePath remote_path(std::uint8_t qos, bool link_connected)
{
  return qos != 0 && link_connected ? RemotePath::Tcp : RemotePath::Udp;
}

// Whole / partial / refused / broken send: a negative result without "would block" is a broken connection.
SendResult classify_send(long sent, std::size_t len, bool tail_pending, bool would_block)
{
  if (tail_pending)
  {
    return SendResult::Refused;
  }
  if (sent < 0)
  {
    return would_block ? SendResult::Refused : SendResult::Broken;
  }
  if (sent == 0)
  {
    return SendResult::Refused;
  }
  return static_cast<std::size_t>(sent) >= len ? SendResult::Whole : SendResult::Partial;
}

// Done -> Connected, Failed or the time limit -> Abort, else Wait.
QosStep qos_connect_step(ConnectPoll poll, std::uint32_t now, std::uint32_t started)
{
  if (poll == ConnectPoll::Done)
  {
    return QosStep::Connected;
  }
  if (poll == ConnectPoll::Failed || now - started >= kQosConnectMs)
  {
    return QosStep::Abort;
  }
  return QosStep::Wait;
}

// Round robin over the peers in creation order.
std::size_t next_qos_peer(std::size_t last, std::size_t count)
{
  if (count == 0 || last + 1 >= count)
  {
    return 0;
  }
  return last + 1;
}

// UDP and connections unless held; the listener only with a free slot.
WaitSet wait_set(bool udp_held, bool tcp_held, bool slot_free)
{
  WaitSet set;
  set.udp = !udp_held;
  set.listener = slot_free;
  set.connections = !tcp_held;
  return set;
}

// Data left after the budget -> plain delay.
bool sleep_on_sockets(bool more_waiting)
{
  return !more_waiting;
}

} // namespace grenton::proto::tcp
