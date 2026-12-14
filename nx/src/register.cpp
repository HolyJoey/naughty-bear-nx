// Takes the place of the generated naughtybear_register.cpp: one function with 71,037 calls, which Clang compiles for over
// ten minutes. The table in naughtybear_init.cpp has the same entries.

#include "generated/default/naughtybear_init.h"

#include <rex/kernel/function_dispatcher.h>
#include <rex/kernel/module.h>

void naughtybear_RegisterFunctions(rex::kernel::IFunctionRegistrar* registrar) {
    for (const PPCFuncMapping* function = kPPCFuncMappings; function->host; function++)
        registrar->SetFunction(static_cast<u32>(function->address), function->host);
}
