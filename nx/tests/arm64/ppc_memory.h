// Guest memory for the SDK's instruction tests: 4 GB of plain memory with the function table in it.
#pragma once
#include <rex/ppc/context.h>
#include <sys/mman.h>

class TestMemory {
public:
    u8* GetVirtualMembase() { return base_; }
    void SetFunction(u32 address, PPCFunc* function) {
        *reinterpret_cast<PPCFunc**>(base_ + REX_FUNCTION_TABLE_BASE + (u64{address} - REX_CODE_BASE) * 2) = function;
    }

private:
    u8* base_ = static_cast<u8*>(mmap(nullptr, 0x120000000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
};
