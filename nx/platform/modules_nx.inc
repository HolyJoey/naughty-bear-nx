// The linked modules. The name is the id with "-" for "_".
NX_MODULE(rexfilesystem)
NX_MODULE(rexgpu)
NX_MODULE(rexgpu_xenos_null)
NX_MODULE(rexgpu_xenos_vulkan)
NX_MODULE(rexapu)
NX_MODULE(rexhid)
NX_MODULE(rexui)
NX_MODULE(rexkernel)
NX_MODULE(rexxam)
NX_MODULE(rexxbdm)
#ifdef __SWITCH__
NX_MODULE(rexui_nx)
NX_MODULE(rexhid_nx)
NX_MODULE(rexapu_nx)
#else
NX_MODULE(rexui_sdl3)
NX_MODULE(rexhid_sdl3)
NX_MODULE(rexapu_sdl3)
#endif
