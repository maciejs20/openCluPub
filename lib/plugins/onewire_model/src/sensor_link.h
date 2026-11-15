#pragma once

// Connection of one ONEW_SENSOR object as a data source reports it (docs/clu-plugins.md 13.7), shared by the
// 1-Wire bus plugin and an MQTT input channel bound to a sensor:
//   - with a value: the identity report for an object that has none, the connect report (after the value)
//     for an object that is not connected,
//   - when the data ends (the bus lost the sensor, the channel timed out or was paused): the disconnect
//     report once, only for a connected object (a sensor never heard from is never reported lost),
//   - after a Lua load or a new binding: the new object starts disconnected and without the identity; the
//     last value goes to it again only while the source delivers.
// The object itself raises OnConnect / OnDisconnect only on a change of its status (l1WireClass_Isr
// vectors 5 and 6, F-82, F-89).
//
// Pure logic: callable from any task (no I/O, no shared state); one SensorLink belongs to one task.

namespace onewire_model
{

struct SensorLink
{
  bool alive = false;      // a value was posted and the data did not end since
  bool told = false;       // the object got the connect report and no disconnect since
  bool ident_sent = false; // the current object got the identity report (HubSerialNumber, SensorSerialNumber)
  bool lost = false;       // the data ended by a loss (bus failures, timeout), not by a pause
};

// Reports that go to the sensor object with a value or instead of one.
struct SensorReport
{
  bool ident = false;      // identity before the value
  bool connect = false;    // connect report after the value
  bool disconnect = false; // disconnect report (with "no data" of the port)
};

// Reports of a value about to be posted.  Changes nothing: sensor_value_sent() records a posted value, so
// a value the queue refused gets the same reports on the next try.
SensorReport sensor_value_report(const SensorLink &l);

// The value (with the reports of sensor_value_report) was posted: the source delivers, the object is
// connected and has its identity, the sensor is not lost.
void sensor_value_sent(SensorLink &l);

// The data ended: `lost` true for a loss (bus failures, timeout), false for a pause.  The disconnect report
// when the object is connected; nothing for a source that never delivered or already ended, so the
// disconnect is reported once.
SensorReport sensor_end(SensorLink &l, bool lost);

// Lua was loaded again, or the source now feeds another sensor object: that object starts disconnected and
// without the identity.
void sensor_reset(SensorLink &l);

// True when the last value has to be handed over again after sensor_reset(): only while the source
// delivers (a paused or lost sensor stays disconnected in the new object).
bool sensor_replay(const SensorLink &l);

} // namespace onewire_model
