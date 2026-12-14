// The runtime loads its parts as shared libraries. On the Switch they are all linked into the program, and this table
// takes the place of the library files. The build gives each module's entry points its own name (see CMakeLists.txt).

#include <rex/module.h>
#include <rex/platform/dynlib.h>

#include <cstring>

#ifdef __SWITCH__
// nx/dkvk, the Vulkan of this port
extern "C" void* dkvkGetSymbol(const char* name);
#else
#include <dlfcn.h>
#endif

namespace rex::platform {

namespace {

struct LinkedModule {
    std::string_view name;
    CreateInterfaceFn create;
    EnumerateInterfacesFn enumerate;
    const char* (*identity)();
};

} // namespace

#define NX_MODULE(id)                                                                  \
    extern "C" IInterface* ReXCreateInterface_##id(const char* name, u32 version);     \
    extern "C" u32 ReXEnumerateInterfaces_##id(InterfaceType* out, u32 capacity);      \
    extern "C" const char* ReXBuildIdentity_##id();
#include "modules_nx.inc"
#undef NX_MODULE

static std::string NameOf(std::string_view id) {
    std::string name(id);
    for (char& c : name)
        if (c == '_') c = '-';
    return name;
}

static const std::vector<LinkedModule>& Modules() {
    static const std::vector<std::string> names = {
#define NX_MODULE(id) NameOf(#id),
#include "modules_nx.inc"
#undef NX_MODULE
    };
    static const std::vector<LinkedModule> modules = [] {
        std::vector<LinkedModule> list;
#define NX_MODULE(id) \
    list.push_back({names[list.size()], ReXCreateInterface_##id, ReXEnumerateInterfaces_##id, ReXBuildIdentity_##id});
#include "modules_nx.inc"
#undef NX_MODULE
        return list;
    }();
    return modules;
}

// The one library that isn't a module: Vulkan. On the PC the real one, on the Switch dkvk.
#ifdef __SWITCH__
static constexpr std::string_view kVulkan = "dkvk";
static void* OpenVulkan() { return reinterpret_cast<void*>(&dkvkGetSymbol); }
static void* VulkanSymbol(const char* name) { return dkvkGetSymbol(name); }
#else
static constexpr std::string_view kVulkan = "libvulkan.so"; // the stem of libvulkan.so.1
static void* OpenVulkan() {
    static void* library = dlopen("libvulkan.so.1", RTLD_NOW);
    return library;
}
static void* VulkanSymbol(const char* name) { return dlsym(OpenVulkan(), name); }
#endif

DynamicLibrary::~DynamicLibrary() = default;

DynamicLibrary::DynamicLibrary(DynamicLibrary&& other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)), last_error_(std::move(other.last_error_)) {}

DynamicLibrary& DynamicLibrary::operator=(DynamicLibrary&& other) noexcept {
    if (this != &other) {
        handle_ = std::exchange(other.handle_, nullptr);
        last_error_ = std::move(other.last_error_);
    }
    return *this;
}

bool DynamicLibrary::Load(const std::filesystem::path& path, SymbolResolution) {
    Close();
    const std::string stem = path.stem().string(); // lib<name>.so
    for (const LinkedModule& module : Modules()) {
        if (stem != "lib" + std::string(module.name)) continue;
        handle_ = const_cast<LinkedModule*>(&module);
        last_error_.clear();
        return true;
    }
    if (stem == kVulkan && (handle_ = OpenVulkan())) {
        last_error_.clear();
        return true;
    }
    last_error_ = stem + " is not part of this program";
    return false;
}

bool DynamicLibrary::Attach(const std::filesystem::path& path) {
    return Load(path, SymbolResolution::kLazy);
}

void DynamicLibrary::Close() {
    handle_ = nullptr;
}

void* DynamicLibrary::GetRawSymbol(const char* name) const {
    if (!handle_) return nullptr;
    if (handle_ == OpenVulkan()) return VulkanSymbol(name);
    const auto* module = static_cast<const LinkedModule*>(handle_);
    if (!std::strcmp(name, kCreateInterfaceSymbol)) return reinterpret_cast<void*>(module->create);
    if (!std::strcmp(name, kEnumerateInterfacesSymbol)) return reinterpret_cast<void*>(module->enumerate);
    if (!std::strcmp(name, kBuildIdentitySymbol)) return reinterpret_cast<void*>(module->identity);
    return nullptr;
}

} // namespace rex::platform
