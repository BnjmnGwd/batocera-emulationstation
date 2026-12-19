#pragma once
#ifndef ES_APP_GUIS_GUI_BATEQ_H
#define ES_APP_GUIS_GUI_BATEQ_H

class Window;
class GuiSettings;

// ESPro's controls for BatEQ, the equaliser daemon that sits in front of the whole audio output.
// ES only displays and drives it : every change is a call of the `bateq` command ( setting espro.bateq.command,
// /userdata/system/bateq/bateq by default ), always with --json, on a worker thread. BatEQ keeps the state.
class GuiBatEq
{
public:
	// The EQUALISER group ( status, preset, bass, treble, delay ), for a settings screen
	static void addGroup(Window* window, GuiSettings* gui, bool withHeader = true);

	// The equaliser's own settings screen : what the equaliser widget in the system view opens
	static void show(Window* window);
};

#endif
