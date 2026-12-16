#pragma once
// The main loop watchdog (MK66 PlatformImpl.cpp, IMX FaultRestart.cpp): it trips after 10 s without a kick and restarts the unit. loop() kicks
// it once per pass, so a core routine that stays in one call on the main loop for seconds (a bake writing 254 pattern files, a wait on the
// file manager) kicks it itself. On the host (ui_shot) host_stubs.cpp counts the calls.
extern "C" void ffWdogKick();
