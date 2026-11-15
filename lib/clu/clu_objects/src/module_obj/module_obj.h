#pragma once

// Class 2 plugin: the module object from om.lua (OBJECT:new(2, 0x<SN>, 0x<hwType>, "<snhex>")), made like the
// CLU's lModuleClass (F-91, D-28): an object for every module, also one that is not on the panel's module list,
// with one feature, 0 Connected (true only for a module on the list), no methods; nil only when the CLU module
// pool of its hardware type is full.  Its construct callback stores the SN in the Vm slot, where the elements of
// the module (DIN, DOUT) read it.  Used from the grenton task only.

namespace clu_objects::module_obj
{

// Registers class 2 in the class catalogue.  Returns false when the class is already taken
// or the catalogue is full.
bool register_plugin();

} // namespace clu_objects::module_obj
