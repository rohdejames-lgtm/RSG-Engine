#include "stdafx.h"
#include "igame_level.h"

//#include "xr_effgamma.h"
#include "x_ray.h"
#include "xr_ioconsole.h"
#include "xr_ioc_cmd.h"
//#include "fbasicvisual.h"
#include "cameramanager.h"
#include "environment.h"
#include "IGame_Persistent.h"
#include "xr_input.h"
#include "CustomHUD.h"

#include "../Include/xrRender/RenderDeviceRender.h"

#include "xr_object.h"
#include "../xrCore/files_warm.h"
#include "MonitorList.h"
#include "renderdoc_integration.h"

xr_token* vid_quality_token = NULL;

u32 g_screenmode = 1;
xr_token screen_mode_tokens[] =
{
	{"fullscreen", 2},
	{"borderless", 1},
	{"windowed", 0},
	{0, 0}
};

xr_token vid_bpp_token[] =
{
	{"16", 16},
	{"32", 32},
	{0, 0}
};

extern float r_wallmarks_ssa_k;
extern BOOL r_wallmarks_static;
extern BOOL r_wallmarks_dynamic;
//-----------------------------------------------------------------------

void IConsole_Command::add_to_LRU(shared_str const& arg)
{
	if (arg.size() == 0 || bEmptyArgsHandled)
	{
		return;
	}

	bool dup = (std::find(m_LRU.begin(), m_LRU.end(), arg) != m_LRU.end());
	if (!dup)
	{
		m_LRU.push_back(arg);
		if (m_LRU.size() > LRU_MAX_COUNT)
		{
			m_LRU.erase(m_LRU.begin());
		}
	}
}

void IConsole_Command::add_LRU_to_tips(vecTips& tips)
{
	vecLRU::reverse_iterator it_rb = m_LRU.rbegin();
	vecLRU::reverse_iterator it_re = m_LRU.rend();
	for (; it_rb != it_re; ++it_rb)
	{
		tips.push_back((*it_rb));
	}
}

// =======================================================

class CCC_Quit : public IConsole_Command
{
public:
	CCC_Quit(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };

	virtual void Execute(LPCSTR args)
	{
		// TerminateProcess(GetCurrentProcess(),0);
		Console->Hide();
		Engine.Event.Defer("KERNEL:disconnect");
		Engine.Event.Defer("KERNEL:quit");
	}
};

#if XRCORE_PROFILER == PROFILER_OPTICK
// Records the given number of frames in the profiler and saves them to logs\optick.opt
extern ENGINE_API int g_prof_capture_frames;
class CCC_ProfCapture : public IConsole_Command
{
public:
	CCC_ProfCapture(LPCSTR N) : IConsole_Command(N) {}

	virtual void Execute(LPCSTR args)
	{
		int frames = atoi(args);
		if (frames <= 0)
		{
			InvalidSyntax();
			return;
		}
		if (g_prof_capture_frames > 0)
		{
			Msg("! profiler capture already running, %d frames left", g_prof_capture_frames);
			return;
		}
		PROF_START_CAPTURE();
		g_prof_capture_frames = frames;
	}

	virtual void Info(TInfo& I)
	{
		xr_strcpy(I, sizeof(I), "frame count, records that many frames to logs\\optick.opt");
	}
};
#endif

//-----------------------------------------------------------------------
#ifdef DEBUG_MEMORY_MANAGER
class CCC_MemStat : public IConsole_Command
{
public:
    CCC_MemStat(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };
    virtual void Execute(LPCSTR args)
    {
        string_path fn;
        if (args&&args[0]) xr_sprintf(fn, sizeof(fn), "%s.dump", args);
        else strcpy_s_s(fn, sizeof(fn), "x:\\$memory$.dump");
        Memory.mem_statistic(fn);
        // g_pStringContainer->dump ();
        // g_pSharedMemoryContainer->dump ();
    }
};
#endif // DEBUG_MEMORY_MANAGER

#ifdef DEBUG_MEMORY_MANAGER
class CCC_DbgMemCheck : public IConsole_Command
{
public:
    CCC_DbgMemCheck(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };
    virtual void Execute(LPCSTR args) { if (Memory.debug_mode) { Memory.dbg_check(); } else { Msg("~ Run with -mem_debug options."); } }
};
#endif // DEBUG_MEMORY_MANAGER

class CCC_DbgStrCheck : public IConsole_Command
{
public:
	CCC_DbgStrCheck(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };
	virtual void Execute(LPCSTR args) { g_pStringContainer->verify(); }
};

class CCC_DbgStrDump : public IConsole_Command
{
public:
	CCC_DbgStrDump(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };
	virtual void Execute(LPCSTR args) { g_pStringContainer->dump(); }
};

class CCC_RenderDoc : public IConsole_Command
{
protected:
	int Value(LPCSTR args, int fallback) { return (args && args[0]) ? atoi(args) : fallback; }

public:
	CCC_RenderDoc(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };
};

class CCC_RenderDocCapture : public CCC_RenderDoc
{
	enum { frames_max = 60 };

public:
	CCC_RenderDocCapture(LPCSTR N) : CCC_RenderDoc(N) {};

	virtual void Execute(LPCSTR args)
	{
		int frames = Value(args, 1);
		if (frames < 1 || frames > frames_max) InvalidSyntax();
		else renderdoc_trigger_capture(u32(frames));
	}

	virtual void Info(TInfo& I) { xr_sprintf(I, sizeof(I), "frame count in range [1,%d], 1 when omitted", frames_max); }
};

class CCC_RenderDocOpen : public CCC_RenderDoc
{
public:
	CCC_RenderDocOpen(LPCSTR N) : CCC_RenderDoc(N) {};

	virtual void Execute(LPCSTR args) { renderdoc_open_replay_ui(); }
};

class CCC_RenderDocOverlay : public CCC_RenderDoc
{
public:
	CCC_RenderDocOverlay(LPCSTR N) : CCC_RenderDoc(N) {};

	virtual void Execute(LPCSTR args)
	{
		if (!args || !args[0])
		{
			Msg("* [RDC] overlay %s", renderdoc_overlay_enabled() ? "on" : "off");
			return;
		}

		int visible = Value(args, 0);
		if (visible < 0 || visible > 1) InvalidSyntax();
		else renderdoc_set_overlay(visible != 0);
	}

	virtual void Info(TInfo& I) { xr_strcpy(I, "0 hides, 1 shows, empty prints the state"); }
};

//-----------------------------------------------------------------------
class CCC_MotionsStat : public IConsole_Command
{
public:
	CCC_MotionsStat(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };

	virtual void Execute(LPCSTR args)
	{
		//g_pMotionsContainer->dump();
		// TODO: move this console commant into renderer
		VERIFY(0);
	}
};

class CCC_TexturesStat : public IConsole_Command
{
public:
	CCC_TexturesStat(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };

	virtual void Execute(LPCSTR args)
	{
		Device.DumpResourcesMemoryUsage();
		//Device.Resources->_DumpMemoryUsage();
		// TODO: move this console commant into renderer
		//VERIFY(0);
	}
};

//-----------------------------------------------------------------------
class CCC_E_Dump : public IConsole_Command
{
public:
	CCC_E_Dump(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };

	virtual void Execute(LPCSTR args)
	{
		Engine.Event.Dump();
	}
};

class CCC_E_Signal : public IConsole_Command
{
public:
	CCC_E_Signal(LPCSTR N) : IConsole_Command(N)
	{
	};

	virtual void Execute(LPCSTR args)
	{
		char Event[128], Param[128];
		Event[0] = 0;
		Param[0] = 0;
		sscanf(args, "%[^,],%s", Event, Param);
		Engine.Event.Signal(Event, (u64)Param);
	}
};


//-----------------------------------------------------------------------
class CCC_Help : public IConsole_Command
{
public:
	CCC_Help(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };

	virtual void Execute(LPCSTR args)
	{
		Log("- --- Command listing: start ---");
		CConsole::vecCMD_IT it;
		for (it = Console->Commands.begin(); it != Console->Commands.end(); it++)
		{
			IConsole_Command& C = *(it->second);
			TStatus _S;
			C.Status(_S);
			TInfo _I;
			C.Info(_I);

			Msg("%-20s (%-10s) --- %s", C.Name(), _S, _I);
		}
		Log("Key: Ctrl + A         === Select all ");
		Log("Key: Ctrl + C         === Copy to clipboard ");
		Log("Key: Ctrl + V         === Paste from clipboard ");
		Log("Key: Ctrl + X         === Cut to clipboard ");
		Log("Key: Ctrl + Z         === Undo ");
		Log("Key: Ctrl + Insert    === Copy to clipboard ");
		Log("Key: Shift + Insert   === Paste from clipboard ");
		Log("Key: Shift + Delete   === Cut to clipboard ");
		Log("Key: Insert           === Toggle mode <Insert> ");
		Log("Key: Back / Delete          === Delete symbol left / right ");

		Log("Key: Up   / Down            === Prev / Next command in tips list ");
		Log("Key: Ctrl + Up / Ctrl + Down === Prev / Next executing command ");
		Log("Key: Left, Right, Home, End {+Shift/+Ctrl}       === Navigation in text ");
		Log("Key: PageUp / PageDown      === Scrolling history ");
		Log("Key: Tab  / Shift + Tab     === Next / Prev possible command from list");
		Log("Key: Enter  / NumEnter      === Execute current command ");

		Log("- --- Command listing: end ----");
	}
};

class CCC_DumpCVars : public IConsole_Command
{
public:
	CCC_DumpCVars(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; }

	virtual void Execute(LPCSTR args)
	{
		Log("- --- Console variables: start ---");
		for (const auto& command : Console->Commands)
		{
			IConsole_Command::TStatus status;
			command.second->Status(status);
			if (status[0])
				Msg("%s %s", command.second->Name(), status);
		}
		Log("- --- Console variables: end ---");
	}
};


XRCORE_API void _dump_open_files(int mode);

class CCC_DumpOpenFiles : public IConsole_Command
{
public:
	CCC_DumpOpenFiles(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = FALSE; };

	virtual void Execute(LPCSTR args)
	{
		int _mode = atoi(args);
		_dump_open_files(_mode);
	}
};

//-----------------------------------------------------------------------
class CCC_SaveCFG : public IConsole_Command
{
public:
	CCC_SaveCFG(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };

	virtual void Execute(LPCSTR args)
	{
		string_path cfg_full_name;
		xr_strcpy(cfg_full_name, (xr_strlen(args) > 0) ? args : Console->ConfigFile);

		bool b_abs_name = xr_strlen(cfg_full_name) > 2 && cfg_full_name[1] == ':';

		if (!b_abs_name)
			FS.update_path(cfg_full_name, "$app_data_root$", cfg_full_name);

		if (strext(cfg_full_name))
			*strext(cfg_full_name) = 0;
		xr_strcat(cfg_full_name, ".ltx");

		BOOL b_allow = TRUE;
		if (FS.exist(cfg_full_name))
			b_allow = SetFileAttributes(cfg_full_name, FILE_ATTRIBUTE_NORMAL);

		if (b_allow)
		{
			IWriter* F = FS.w_open(cfg_full_name);
			CConsole::vecCMD_IT it;
			for (it = Console->Commands.begin(); it != Console->Commands.end(); it++)
				it->second->Save(F);
			FS.w_close(F);
			Msg("Config-file [%s] saved successfully", cfg_full_name);
		}
		else
			Msg("!Cannot store config file [%s]", cfg_full_name);
	}
};

CCC_LoadCFG::CCC_LoadCFG(LPCSTR N) : IConsole_Command(N)
{
};

void CCC_LoadCFG::Execute(LPCSTR args)
{
	Msg("Executing config-script \"%s\"...", args);
	string_path cfg_name;

	xr_strcpy(cfg_name, args);
	if (strext(cfg_name)) *strext(cfg_name) = 0;
	xr_strcat(cfg_name, ".ltx");

	string_path cfg_full_name;

	FS.update_path(cfg_full_name, "$app_data_root$", cfg_name);

	if (NULL == FS.exist(cfg_full_name))
		FS.update_path(cfg_full_name, "$fs_root$", cfg_name);

	if (NULL == FS.exist(cfg_full_name))
		xr_strcpy(cfg_full_name, cfg_name);

	IReader* F = FS.r_open(cfg_full_name);

	string1024 str;
	if (F != NULL)
	{
		while (!F->eof())
		{
			F->r_string(str, sizeof(str));
			if (allow(str))
				Console->Execute(str);
		}
		FS.r_close(F);
		Msg("[%s] successfully loaded.", cfg_full_name);
	}
	else
	{
		Msg("! Cannot open script file [%s]", cfg_full_name);
	}
}

CCC_LoadCFG_custom::CCC_LoadCFG_custom(LPCSTR cmd)
	: CCC_LoadCFG(cmd)
{
	xr_strcpy(m_cmd, cmd);
};

bool CCC_LoadCFG_custom::allow(LPCSTR cmd)
{
	return (cmd == strstr(cmd, m_cmd));
};

//-----------------------------------------------------------------------
class CCC_Start : public IConsole_Command
{
	void parse(LPSTR dest, LPCSTR args, LPCSTR name)
	{
		dest[0] = 0;
		if (strstr(args, name))
			sscanf(strstr(args, name) + xr_strlen(name), "(%[^)])", dest);
	}

	void protect_Name_strlwr(LPSTR str)
	{
		string4096 out;
		xr_strcpy(out, sizeof(out), str);
		strlwr(str);

		LPCSTR name_str = "name=";
		LPCSTR name1 = strstr(str, name_str);
		if (!name1 || !xr_strlen(name1))
		{
			return;
		}
		int begin_p = xr_strlen(str) - xr_strlen(name1) + xr_strlen(name_str);
		if (begin_p < 1)
		{
			return;
		}

		LPCSTR name2 = strchr(name1, '/');
		int end_p = xr_strlen(str) - ((name2) ? xr_strlen(name2) : 0);
		if (begin_p >= end_p)
		{
			return;
		}
		for (int i = begin_p; i < end_p; ++i)
		{
			str[i] = out[i];
		}
	}

public:
	CCC_Start(LPCSTR N) : IConsole_Command(N) { bLowerCaseArgs = false; };

	virtual void Execute(LPCSTR args)
	{
		/* if (g_pGameLevel) {
		 Log ("! Please disconnect/unload first");
		 return;
		 }
		 */
		string4096 op_server, op_client, op_demo;
		op_server[0] = 0;
		op_client[0] = 0;

		parse(op_server, args, "server"); // 1. server
		parse(op_client, args, "client"); // 2. client
		parse(op_demo, args, "demo"); // 3. demo

		strlwr(op_server);
		protect_Name_strlwr(op_client);

		if (!op_client[0] && strstr(op_server, "single"))
			xr_strcpy(op_client, "localhost");

		if ((0 == xr_strlen(op_client)) && (0 == xr_strlen(op_demo)))
		{
			Log("! Can't start game without client. Arguments: '%s'.", args);
			return;
		}
		if (g_pGameLevel)
			Engine.Event.Defer("KERNEL:disconnect");

		if (xr_strlen(op_demo))
		{
			Engine.Event.Defer("KERNEL:start_mp_demo", u64(xr_strdup(op_demo)), 0);
		}
		else
		{
			Engine.Event.Defer("KERNEL:start", u64(xr_strlen(op_server) ? xr_strdup(op_server) : 0),
			                   u64(xr_strdup(op_client)));
		}
	}
};

class CCC_Disconnect : public IConsole_Command
{
public:
	CCC_Disconnect(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };

	virtual void Execute(LPCSTR args)
	{
		Engine.Event.Defer("KERNEL:disconnect");
	}
};

//-----------------------------------------------------------------------
class CCC_PART_Export : public IConsole_Command
{
public:
	CCC_PART_Export(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };

	virtual void Execute(LPCSTR args)
	{
		Msg("Exporting particles...");
		Render->ExportParticles();
	}
};

class CCC_PART_Import : public IConsole_Command
{
public:
	CCC_PART_Import(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };

	virtual void Execute(LPCSTR args)
	{
		Msg("Importing particles...");
		Render->ImportParticles();
	}
};

//-----------------------------------------------------------------------
class CCC_VID_Reset : public IConsole_Command
{
public:
	CCC_VID_Reset(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };

	virtual void Execute(LPCSTR args)
	{
		if (Device.b_is_Ready)
		{
			Device.Reset();
		}
	}
};

class CCC_VidMode : public CCC_Token
{
	u32 _dummy;
public:
	CCC_VidMode(LPCSTR N) : CCC_Token(N, &_dummy, NULL) { bEmptyArgsHandled = FALSE; };

	virtual void Execute(LPCSTR args)
	{
		u32 _w, _h;
		int cnt = sscanf(args, "%dx%d", &_w, &_h);
		if (cnt == 2)
		{
			const bool changed = (psCurrentVidMode[0] != _w) || (psCurrentVidMode[1] != _h);
			psCurrentVidMode[0] = _w;
			psCurrentVidMode[1] = _h;
			if (changed && Device.b_is_Ready)
				Device.Reset();
		}
		else
		{
			Msg("! Wrong video mode [%s]", args);
			return;
		}
	}

	virtual void Status(TStatus& S)
	{
		xr_sprintf(S, sizeof(S), "%dx%d", psCurrentVidMode[0], psCurrentVidMode[1]);
	}

	virtual xr_token* GetToken() { return vid_mode_token; }

	virtual void Info(TInfo& I)
	{
		xr_strcpy(I, sizeof(I), "change screen resolution WxH");
	}

	virtual void fill_tips(vecTips& tips, u32 mode)
	{
		TStatus str, cur;
		Status(cur);

		bool res = false;
		xr_token* tok = GetToken();
		while (tok->name && !res)
		{
			if (!xr_strcmp(tok->name, cur))
			{
				xr_sprintf(str, sizeof(str), "%s (current)", tok->name);
				tips.push_back(str);
				res = true;
			}
			tok++;
		}
		if (!res)
		{
			tips.push_back("--- (current)");
		}
		tok = GetToken();
		while (tok->name)
		{
			tips.push_back(tok->name);
			tok++;
		}
	}
};

extern void GetMonitorResolution(u32& horizontal, u32& vertical);
extern void GetMonitorPosition(int& x, int& y);

class CCC_Screenmode : public CCC_Token
{
public:
	CCC_Screenmode(LPCSTR N) : CCC_Token(N, &g_screenmode, screen_mode_tokens){};

	virtual void Execute(LPCSTR args)
	{
		u32 prev_mode = g_screenmode;
		CCC_Token::Execute(args);

		if (!Device.b_is_Ready)
			return;

		if ((prev_mode != g_screenmode))
		{
			// TODO: If you enable the debug layer for DX11 and switch between fullscreen and windowed a few times,
			// you'll occasionally see the following error in the output:
			// DXGI ERROR: IDXGISwapChain::Present: The application has not called ResizeBuffers or re-created the SwapChain after a fullscreen or windowed transition. Flip model swapchains (DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL and DXGI_SWAP_EFFECT_FLIP_DISCARD) are required to do so. [ MISCELLANEOUS ERROR #117: ]
			// This shouldn't happen if we're calling reset on FS/Windowed transitions, I tried logging where Present()
			// is called as well as where ResizeBuffers and SetFullscreenState are called, and the debug output looks like this:
			//
			// Present()
			// SetFullscreenState()
			// [ERROR MESSAGE FROM ABOVE]
			// ResizeBuffers()
			// Present()
			//
			// Which makes no sense, it's impossible for us to have called Present between SetFullscreenState and ResizeBuffers
			// so DX11 must be doing it automatically
			//
			// These threads might be relevant for someone looking into this:
			// https://www.gamedev.net/forums/topic/652626-resizebuffers-bug/
			// https://www.gamedev.net/forums/topic/667426-dxgi-altenter-behaves-inconsistently/
			// https://www.gamedev.net/forums/topic/687484-correct-way-of-creating-the-swapchain-fullscreenwindowedvsync-about-refresh-rate/
			//
			// but the fixes make no sense and contradicts MSDN, and this isn't a major priority since ResizeBuffers is called
			// immediately after (before our Present call) so it works, just so stupid

			if (Device.b_is_Ready) {
				Device.Reset();
			}
		}

		RECT winRect;
		GetClientRect(Device.m_hWnd, &winRect);
		Device.clientWidth = winRect.right;
		Device.clientHeight = winRect.bottom;
		MapWindowPoints(Device.m_hWnd, nullptr, reinterpret_cast<LPPOINT>(&winRect), 2);
		ClipCursor(&winRect);
	}
};
//-----------------------------------------------------------------------
class CCC_SND_Restart : public IConsole_Command
{
public:
	CCC_SND_Restart(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };

	virtual void Execute(LPCSTR args)
	{
		Sound->_restart();
	}
};

//-----------------------------------------------------------------------
float ps_gamma = 1.f, ps_brightness = 1.f, ps_contrast = 1.f;

class CCC_Gamma : public CCC_Float
{
public:
	CCC_Gamma(LPCSTR N, float* V) : CCC_Float(N, V, 0.5f, 1.5f)
	{
	}

	virtual void Execute(LPCSTR args)
	{
		CCC_Float::Execute(args);
		//Device.Gamma.Gamma (ps_gamma);
		Device.m_pRender->setGamma(ps_gamma);
		//Device.Gamma.Brightness (ps_brightness);
		Device.m_pRender->setBrightness(ps_brightness);
		//Device.Gamma.Contrast (ps_contrast);
		Device.m_pRender->setContrast(ps_contrast);
		//Device.Gamma.Update ();
		Device.m_pRender->updateGamma();
	}
};

extern void updateCurrentScope();
class CCC_ScopeFactor : public CCC_Float
{
public:
	CCC_ScopeFactor(LPCSTR N, float* V) : CCC_Float(N, V, 0.01f, 1.0f)
	{
	}

	virtual void Execute(LPCSTR args)
	{
		CCC_Float::Execute(args);
		updateCurrentScope();
	}
};

//-----------------------------------------------------------------------
/*
#ifdef DEBUG
extern INT g_bDR_LM_UsePointsBBox;
extern INT g_bDR_LM_4Steps;
extern INT g_iDR_LM_Step;
extern Fvector g_DR_LM_Min, g_DR_LM_Max;

class CCC_DR_ClearPoint : public IConsole_Command
{
public:
CCC_DR_ClearPoint(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };
virtual void Execute(LPCSTR args) {
g_DR_LM_Min.x = 1000000.0f;
g_DR_LM_Min.z = 1000000.0f;

g_DR_LM_Max.x = -1000000.0f;
g_DR_LM_Max.z = -1000000.0f;

Msg("Local BBox (%f, %f) - (%f, %f)", g_DR_LM_Min.x, g_DR_LM_Min.z, g_DR_LM_Max.x, g_DR_LM_Max.z);
}
};

class CCC_DR_TakePoint : public IConsole_Command
{
public:
CCC_DR_TakePoint(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = TRUE; };
virtual void Execute(LPCSTR args) {
Fvector CamPos = Device.vCameraPosition;

if (g_DR_LM_Min.x > CamPos.x) g_DR_LM_Min.x = CamPos.x;
if (g_DR_LM_Min.z > CamPos.z) g_DR_LM_Min.z = CamPos.z;

if (g_DR_LM_Max.x < CamPos.x) g_DR_LM_Max.x = CamPos.x;
if (g_DR_LM_Max.z < CamPos.z) g_DR_LM_Max.z = CamPos.z;

Msg("Local BBox (%f, %f) - (%f, %f)", g_DR_LM_Min.x, g_DR_LM_Min.z, g_DR_LM_Max.x, g_DR_LM_Max.z);
}
};

class CCC_DR_UsePoints : public CCC_Integer
{
public:
CCC_DR_UsePoints(LPCSTR N, int* V, int _min=0, int _max=999) : CCC_Integer(N, V, _min, _max) {};
virtual void Save (IWriter *F) {};
};
#endif
*/

ENGINE_API BOOL r2_sun_static = TRUE;
ENGINE_API BOOL r2_advanced_pp = FALSE; // advanced post process and effects

u32 renderer_value = 3;

//void fill_render_mode_list();
//void free_render_mode_list();

class CCC_r2 : public CCC_Token
{
	typedef CCC_Token inherited;
public:
	CCC_r2(LPCSTR N) : inherited(N, &renderer_value, NULL) { renderer_value = 0; };

	virtual ~CCC_r2()
	{
		//free_render_mode_list();
	}

	virtual void Execute(LPCSTR args)
	{
		//fill_render_mode_list ();
		// vid_quality_token must be already created!
		tokens = vid_quality_token;

		inherited::Execute(args);
		// 0 - r1
		// 1..3 - r2
		// 4 - r3
		LPCSTR renderer_name = "";
		for (int i = 0; vid_quality_token[i].name; i++)
			if (i == renderer_value)
				renderer_name = vid_quality_token[i].name;

		bool isR2 = strcmp("renderer_r2a", renderer_name) == 0;
		isR2 |= strcmp("renderer_r2", renderer_name) == 0;
		isR2 |= strcmp("renderer_r2.5", renderer_name) == 0;
		psDeviceFlags.set(rsR2, isR2);
		psDeviceFlags.set(rsR3, strcmp("renderer_r3", renderer_name) == 0);
		psDeviceFlags.set(rsR4, strcmp("renderer_r4", renderer_name) == 0);

		r2_sun_static = strcmp("renderer_r1", renderer_name) == 0;
		r2_sun_static |= strcmp("renderer_r2a", renderer_name) == 0;

		r2_advanced_pp = strcmp("renderer_r2.5", renderer_name) == 0;
		r2_advanced_pp |= strcmp("renderer_r3", renderer_name) == 0;
		r2_advanced_pp |= strcmp("renderer_r4", renderer_name) == 0;
	}

	virtual void Status(TStatus& S)
	{
		tokens = vid_quality_token;

		if (tokens == nullptr)
			Engine.External.CreateRendererList();

		while (tokens->name)
		{
			if (tokens->id == (int)(*value))
			{
				xr_strcpy(S, tokens->name);
				return;
			}
			tokens++;
		}
		xr_strcpy(S, "?");
		return;
	}

	virtual void Save(IWriter* F)
	{
		//fill_render_mode_list ();
		tokens = vid_quality_token;
		if (!Core.ParamsData.test(ECoreParams::r2))
		{
			inherited::Save(F);
		}
	}

	virtual xr_token* GetToken()
	{
		tokens = vid_quality_token;
		return inherited::GetToken();
	}
};
#ifndef DEDICATED_SERVER
class CCC_soundDevice : public CCC_Token
{
	typedef CCC_Token inherited;
	u32 _dummy;
public:
	CCC_soundDevice(LPCSTR N) : inherited(N, &_dummy, NULL)
	{
		bLowerCaseArgs = FALSE;
	};

	virtual ~CCC_soundDevice()
	{
	}

	virtual void Execute(LPCSTR args)
	{
		GetToken();
		if (!tokens) return;

		bool device_changed = _stricmp(args, snd_device_name.c_str()) != 0;
		if (!device_changed)
			return;

		// If sound system is fully initialized, use switch_device which validates and sets name
		// Otherwise (during init phase), just set the name for _initialize(1) to use
		if (Sound && Sound->is_ready())
			Sound->switch_device(args);
		else
			snd_device_name = args;
	}

	virtual void Status(TStatus& S)
	{
		xr_strcpy(S, sizeof(S), snd_device_name.c_str());
	}

	virtual xr_token* GetToken()
	{
		tokens = snd_devices_token;
		return inherited::GetToken();
	}

	virtual void Save(IWriter* F)
	{
		F->w_printf("%s %s\r\n", cName, snd_device_name.c_str());
	}
};
#endif


#ifndef DEDICATED_SERVER
class CCC_VidMonitor : public CCC_Token
{
	typedef CCC_Token inherited;
	u32 _dummy;
public:
	CCC_VidMonitor(LPCSTR N) : inherited(N, &_dummy, NULL)
	{
		bLowerCaseArgs = FALSE;
	}

	virtual ~CCC_VidMonitor()
	{
	}

	virtual void Execute(LPCSTR args) override
	{
		if (!Device.b_is_Ready)
		{
			vid_monitor_name = args;
			ResetStartupMonitor();
			return;
		}

		vid_monitor_name = args;

		HMONITOR h = ResolveSelectedMonitor();
		if (!h)
		{
			POINT p;
			GetCursorPos(&p);
			h = MonitorFromPoint(p, MONITOR_DEFAULTTOPRIMARY);
		}

		if (!Device.ChangeOutputMonitor(h))
			Msg("! vid_monitor: live switch unavailable; restart to apply '%s'", args);
	}

	virtual void Status(TStatus& S)
	{
		xr_strcpy(S, sizeof(S), vid_monitor_name.c_str());
	}

	virtual xr_token* GetToken()
	{
		tokens = vid_monitor_token;
		return inherited::GetToken();
	}

	virtual void Save(IWriter* F)
	{
		F->w_printf("%s %s\r\n", cName, vid_monitor_name.c_str());
	}
};
#endif

//-----------------------------------------------------------------------
class CCC_ExclusiveMode : public IConsole_Command
{
private:
	typedef IConsole_Command inherited;

public:
	CCC_ExclusiveMode(LPCSTR N) :
		inherited(N)
	{
	}

	virtual void Execute(LPCSTR args)
	{
		bool value = false;
		if (!xr_strcmp(args, "on"))
			value = true;
		else if (!xr_strcmp(args, "off"))
			value = false;
		else if (!xr_strcmp(args, "true"))
			value = true;
		else if (!xr_strcmp(args, "false"))
			value = false;
		else if (!xr_strcmp(args, "1"))
			value = true;
		else if (!xr_strcmp(args, "0"))
			value = false;
		else InvalidSyntax();

		pInput->exclusive_mode(value);
	}

	virtual void Save(IWriter* F)
	{
		F->w_printf("input_exclusive_mode %s\r\n", pInput->get_exclusive_mode() ? "on" : "off");
	}
};

class ENGINE_API CCC_HideConsole : public IConsole_Command
{
public:
	CCC_HideConsole(LPCSTR N) : IConsole_Command(N)
	{
		bEmptyArgsHandled = true;
	}

	virtual void Execute(LPCSTR args)
	{
		Console->Hide();
	}

	virtual void Status(TStatus& S)
	{
		S[0] = 0;
	}

	virtual void Info(TInfo& I)
	{
		xr_sprintf(I, sizeof(I), "hide console");
	}
};

class CCC_SoundParamsSmoothing : public CCC_Integer
{
public:
	CCC_SoundParamsSmoothing(LPCSTR N, int* V, int _min = 0, int _max = 999) : CCC_Integer(N, V, _min, _max) {};

	virtual void Execute(LPCSTR args)
	{
		CCC_Integer::Execute(args);
		soundSmoothingParams::alpha = soundSmoothingParams::getAlpha();
	}
};

class CCC_Editor : public IConsole_Command
{
public:
	CCC_Editor(pcstr name) : IConsole_Command(name) { bEmptyArgsHandled = true; }
	void Execute(pcstr args) override
	{
		Device.imgui().Show(true);
	}
};

// Re-read env modifiers for the current level
class CCC_EnvModsReload : public IConsole_Command
{
public:
	CCC_EnvModsReload(pcstr name) : IConsole_Command(name) { bEmptyArgsHandled = true; }
	void Execute(pcstr args) override
	{
		if (!g_pGameLevel || !g_pGamePersistent)
		{
			Log("! env_mods_reload: no level loaded");
			return;
		}
		CEnvironment& env = g_pGamePersistent->Environment();
		env.mods_reload();
		Msg("* env_mods_reload: %u modifier(s) active", u32(env.Modifiers.size()));
	}
};

ENGINE_API float psHUD_FOV_def = 0.45f;
ENGINE_API float psHUD_FOV = psHUD_FOV_def;
ENGINE_API float psCamAttachedFOV = 83.f;

float psCAM_ATTACHED_FOV = 1.0;

//extern int psSkeletonUpdate;
extern int rsDVB_Size;
extern int rsDIB_Size;
extern int psNET_ClientUpdate;
extern int psNET_ClientPending;
extern int psNET_ServerUpdate;
extern int psNET_ServerPending;
extern int psNET_DedicatedSleep;
extern char psNET_Name[32];
extern Flags32 psEnvFlags;
//extern float r__dtex_range;

extern int g_ErrorLineCount;

ENGINE_API int ps_r__Supersample = 1;
ENGINE_API float ps_r2_sun_shafts_min = 0.f;
ENGINE_API float ps_r2_sun_shafts_value = 1.f;
ENGINE_API float hit_modifier = 1.0f;

extern float g_dispersion_base;
extern float g_dispersion_factor;
extern int g_ai_unlimited_ammo;
extern ENGINE_API int mt_bones_no_wait;
float g_AimLookFactor = 1.f;

int ps_framelimiter = 0;
int ps_framelimiter_sleep = 0; // 1: the wait of r__framelimit is slept through but for its last 2 ms, 0: the clock is asked all the time
extern u32 g_crosshair_color;
float g_freelook_z_offset;
float g_ironsights_factor = 1.25f;

// crookr fake scope params (sorry)
float scope_fog_interp = 0.15f;
float scope_fog_travel = 0.25f;
float scope_fog_attack = 0.66f;
float scope_fog_mattack = 0.25f;
//float scope_drift_amount = 1.f;
float scope_ca = 0.003f;
float scope_outerblur = 1.0f;
float scope_innerblur = 0.1f;
float scope_scrollpower = 0.66f;
float scope_brightness = 1.0f;
float scope_radius = 0.f;
float scope_fog_radius = 1.25f;
float scope_fog_sharp = 4.0f;
int scope_2dtexactive = 0.0;
Fvector3 ssfx_wetness_multiplier = Fvector3().set(1.0f, 0.3f, 0.0f);

BOOL dump_cvar_enable = TRUE;

extern int ps_rain_wrap;

// rsg_settings: every setting this engine has added, or whose default it has changed, in one table
// "old" is the value that does it the way of the engine before us; 0 where there is none (a size, a number of threads, a count
// for the log). "note" says when a change counts, where that is not at once.
// The defaults are not written here: rsg_settings_snapshot() reads them from the commands themselves before user.ltx is run,
// so a default that the engine picks from the processor (mt_paths) is the right one for this PC.
namespace rsg_settings
{
	struct setting
	{
		LPCSTR name;
		LPCSTR old;
		LPCSTR note;
	};
	static const char at_restart[] = "counts from the next start of the game";
	static const char at_level[] = "counts from the next level load";
	static const setting table[] = {
		// drawing
		{"r2_mt_render", "0", 0},
		{"r2_mt_render_sun_task", 0, 0},
		{"r2_mt_render_details", 0, 0},
		{"r2_mt_render_lights", 0, 0},
		{"r2_mt_render_static", 0, 0},
		{"r2_mt_calculate", 0, 0},
		{"r2_mt_calculate_lights", "0", 0},
		{"r2_mt_particle_vertices", "0", 0},
		{"r2_mt_render_dynamic", "0", 0},
		{"r2_particles_direct", "0", 0},
		{"r2_bones_used_only", "0", 0},
		{"r2_sky_before_wait", "0", 0},
		{"r2_mt_wallmarks", "0", 0},
		{"r2_mt_wallmarks_parts", "0", 0},
		{"r2_wallmarks_direct", "0", 0},
		{"r2_wallmarks_indexed", "0", 0},
		{"r2_wallmarks_seen_bodies", "0", 0},
		{"r2_wallmarks_when_due", "0", 0},
		{"r2_body_marks_wait", "0", 0},
		{"mt_wallmarks", "0", 0},
		{"r2_keep_draw_lists", "0", 0},
		{"r2_ssfx_pos_when_read", "0", 0},
		{"r2_ssfx_sss_ext_skip", "0", 0},
		{"r2_copies_when_read", "0", 0},
		{"r2_sort_keys", "0", 0},
		{"r2_prev_matrix_when_read", "0", 0},
		{"r2_first_key_when_added", "0", 0},
		{"mt_bones_no_wait", "0", 0},
		{"fast_frustum", "0", 0},
		{"reflex_sleep_first", "0", 0},
		{"mt_particles_split", "0", 0},
		{"r2_detail_shared", "0", 0},
		{"rain_wrap", "0", 0},
		{"r__framelimit_sleep", "0", 0},
		{"r2_lamp_body_count", 0, 0},
		// night and lamps
		{"r2_mt_lamps_ahead", "0", 0},
		{"r2_mt_lamp_casters", "0", 0},
		{"r2_lamp_skip_offscreen", "0", 0},
		{"r2_lamp_casters_in_view", "0", 0},
		{"r2_lamp_caster_lists", "0", 0},
		{"r2_lamp_skin_once", "0", 0},
		{"r2_lamp_skin_once_pays", 0, 0},
		{"r2_lamp_atlas_group", "1", 0},
		// NPCs, bullets, bodies
		{"ai_priority", "0", 0},
		{"ai_priority_target_ms", 0, 0},
		{"ai_priority_think_share", 0, 0},
		{"ai_priority_skip_optional", 0, 0},
		{"mt_npc_act", "0", 0},
		{"mt_npc_act_threads", 0, 0},
		{"mt_fire_rays", "0", 0},
		{"mt_npc_gather", "0", 0},
		{"mt_hearing", "0", 0},
		{"mt_hearing_ahead", "0", 0},
		{"sight_rays", "0", 0},
		{"ai_visible_native", "0", 0},
		{"ai_planner_answers", "0", 0},
		{"ai_evaluator_rules", "0", 0},
		{"ai_answers_leave_dead", "0", 0},
		{"ai_answers_look_spread", "0", 0},
		{"mt_paths", "0", 0},
		{"ai_obstacle_clear_time", "0", 0},
		{"ai_obstacle_path_rounds", "0", 0},
		{"ai_level_path_max_per_frame", "0", 0},
		{"ai_sight_find_by_pointer", "0", 0},
		{"vision_forget_known_only", "0", 0},
		{"net_update_when_changed", "0", 0},
		{"mt_net_update", "0", 0},
		{"mt_net_update_crowd", "0", 0},
		{"actor_pickup_near_search", "0", 0},
		{"ai_think_ahead", "0", 0}, // ai_sense_batch is the same switch under its first name
		{"ai_best_weapon_frame_cache", "0", 0},
		{"ai_squad_updates_per_frame", "0", 0},
		{"ai_unseen_update_ms", "0", 0},
		{"ai_unseen_update_dist", 0, 0},
		{"ai_snapshot", "0", 0},
		{"ai_snapshot_relation", "0", 0},
		{"g_heard_enemy_answer_ms", "0", 0},
		{"g_enemy_manager_useful_cache_enemy_time", "0", 0},
		{"g_visible_value_cache_time", "0", 0},
		{"al_smart_cost_limit", "0", 0},
		{"spawn_antifreeze_budget_ms", "0", 0},
		{"scheduler_budget_mode", "0", 0},
		{"scheduler_budget_ms", 0, 0},
		{"scheduler_heavy_us", 0, 0},
		{"scheduler_max_heavy", 0, 0},
		{"scheduler_target_min", 0, 0},
		{"scheduler_target_max", 0, 0},
		{"mt_bullets_rays", "0", 0},
		{"mt_bullets_render_copy", "0", 0},
		{"bullet_update_lookup_once", "0", 0},
		{"ph_islands_parallel", "0", 0},
		{"ph_heap_wake_speed", "0", 0},
		{"ph_quick_shuffle", "0", 0},
		{"ph_solver_rows8", "0", 0},
		{"ph_step_budget", "0", 0},
		{"ph_activate_budget", "0", 0},
		// scripts
		{"lua_lanes", "0", 0},
		{"lua_gc_pace", "0", 0},
		{"lua_gc_budget_us", "0", 0},
		{"lua_near_tables", "0", 0},
		{"ini_text_cache", "0", 0},
		{"shared_str_near", "0", 0},
		{"script_quick_calls", "0", 0},
		{"lua_object_cache", "0", 0},
		{"lua_trace_engine_calls", "0", 0},
		// its old way is 0, but "old" leaves it alone: the script add-on relies on 1, and with 0 a script that keeps a
		// removed object stops the game
		{"lua_dead_object_error", 0, "0 is the old way; \"rsg_settings old\" leaves it, the script add-on needs 1"},
		{"lua_workers", "0", 0},
		{"lua_workers_actor", 0, 0},
		{"lua_workers_jit", 0, 0},
		{"lua_workers_max_age_enemy", 0, 0},
		{"lua_workers_max_age_script", 0, 0},
		{"lua_workers_mem_mb", 0, 0},
		{"ui_script_dialogs_once", "0", 0},
		{"ui_xml_once", "0", 0},
		{"trade_lists_once", "0", 0},
		// loading, saving, memory
		{"mt_save", "0", 0},
		{"spawn_files_ahead", "0", 0},
		{"anims_in_memory", "0", "0 counts in full from the next start of the game"},
		{"files_warm_list", "0", at_restart},
		{"weapon_hud_when_needed", "0", "for weapons that appear from then on"},
		{"cdb_direct_build", "0", at_level},
		{"r__models_idle_levels", "0", "counts when a level is left"},
		{"r4_skies_when_needed", "0", 0},
		{"r4_textures_direct", "0", "for textures loaded from then on"},
		{"r4_tex_stream", "0", at_level},
		{"r4_tex_stream_keep", 0, 0},
		{"mt_log_long_frames", 0, 0},
		// sound
		{"snd_mt_update", "0", 0},
		{"snd_batch_updates", "0", 0},
		{"snd_occlusion_budget", "0", 0},
		{"snd_decode_budget", "0", 0},
		{"snd_cache_on_demand", "0", "counts after snd_restart or the next start of the game"},
		// large maps
		{"ai_vertex_search", "0", 0},
		{"ai_pack_table_in_file", "0", at_level},
		// processor cores
		{"mt_best_cores", "0", 0},
		{"mt_best_cores_free", 0, 0},
		{"mt_ccd", "0", 0},
		{"mt_game_thread", "0", 0},
		// measuring: off by default, no old way
		{"ai_counters", 0, 0},
		{"ai_compare", 0, 0},
		{"ai_compare_log_max", 0, 0},
		{"ai_priority_log", 0, 0},
		{"mt_frame_log", 0, 0},
		{"prof_sample", 0, 0},
		{"prof_sample_all", 0, 0},
	};
	static const u32 count = sizeof(table) / sizeof(table[0]);
	static IConsole_Command::TStatus best[count]; // the value each command had before user.ltx was run; empty = no such command
	static bool taken = false;

	static IConsole_Command* find(LPCSTR name)
	{
		CConsole::vecCMD_IT it = Console->Commands.find(name);
		return it == Console->Commands.end() ? NULL : it->second;
	}

	static const setting* find_setting(LPCSTR name, u32& index)
	{
		for (u32 i = 0; i < count; ++i)
			if (0 == xr_strcmp(table[i].name, name))
			{
				index = i;
				return &table[i];
			}
		return NULL;
	}

	// what: 0 = the engine's defaults, 1 = the old way. Returns how many values it changed
	static u32 apply(int what)
	{
		u32 changed = 0;
		for (u32 i = 0; i < count; ++i)
		{
			LPCSTR value = what ? table[i].old : best[i];
			if (!value || !value[0])
				continue;
			IConsole_Command* c = find(table[i].name);
			if (!c)
				continue;
			IConsole_Command::TStatus before, after;
			c->Status(before);
			c->Execute(value);
			c->Status(after);
			if (xr_strcmp(before, after))
			{
				++changed;
				if (table[i].note)
					Msg("- %s %s -> %s: %s", table[i].name, before, after, table[i].note);
				else
					Msg("- %s %s -> %s", table[i].name, before, after);
			}
		}
		return changed;
	}
}

// Called once, after every part of the game has registered its commands and before user.ltx is run
ENGINE_API void rsg_settings_snapshot()
{
	using namespace rsg_settings;
	if (taken || !Console)
		return;
	taken = true;
	u32 found = 0;
	for (u32 i = 0; i < count; ++i)
	{
		best[i][0] = 0;
		if (IConsole_Command* c = find(table[i].name))
		{
			c->Status(best[i]);
			++found;
		}
	}
	Msg("* rsg_settings: %u of %u settings of this engine found, their defaults are kept", found, count);
}

// For scripts (rsg_setting in Lua). what: 0 = the engine's default on this PC, 1 = the old way, 2 = when a change counts.
// 0 if there is no such setting or no such value
ENGINE_API LPCSTR rsg_settings_value(LPCSTR name, int what)
{
	using namespace rsg_settings;
	u32 i = 0;
	if (!name || !find_setting(name, i))
		return NULL;
	LPCSTR r = what == 0 ? (taken ? best[i] : NULL) : what == 1 ? table[i].old : what == 2 ? table[i].note : NULL;
	return r && r[0] ? r : NULL;
}

class CCC_RsgSettings : public IConsole_Command
{
public:
	CCC_RsgSettings(LPCSTR N) : IConsole_Command(N) { bEmptyArgsHandled = true; }

	virtual void Execute(LPCSTR args)
	{
		using namespace rsg_settings;
		if (!taken)
		{
			Msg("! rsg_settings: the defaults were not read at the start of the game");
			return;
		}
		if (0 == xr_strcmp(args, "best"))
		{
			u32 n = apply(0);
			Msg("* rsg_settings best: the settings of this engine are at its defaults for this PC, %u changed", n);
		}
		else if (0 == xr_strcmp(args, "old"))
		{
			u32 n = apply(1);
			Msg("* rsg_settings old: every setting of this engine that has an old way is set to it, %u changed", n);
			Msg("* rsg_settings old: \"rsg_settings best\" brings the defaults back");
		}
		else if (0 == xr_strcmp(args, "list"))
		{
			Msg("* rsg_settings list: name, value now, default of this engine on this PC, old way");
			for (u32 i = 0; i < count; ++i)
			{
				IConsole_Command* c = find(table[i].name);
				if (!c)
				{
					Msg("  %-42s not in this build", table[i].name);
					continue;
				}
				TStatus now;
				c->Status(now);
				Msg("%s %-42s now %-8s best %-8s old %-4s %s", xr_strcmp(now, best[i]) ? "~" : " ", table[i].name, now, best[i],
				    table[i].old ? table[i].old : "-", table[i].note ? table[i].note : "");
			}
		}
		else
			InvalidSyntax();
	}

	virtual void Info(TInfo& I)
	{
		xr_strcpy(I, "best = the defaults of this engine for this PC, old = the old way wherever there is one, list = show them. "
		             "Graphics, keys and the settings of the original game are not touched");
	}

	virtual void fill_tips(vecTips& tips, u32 mode)
	{
		tips.push_back("best");
		tips.push_back("old");
		tips.push_back("list");
	}
};

void CCC_Register()
{
	CMD1(CCC_RsgSettings, "rsg_settings");
	// General
	CMD1(CCC_Help, "help");
	CMD1(CCC_Quit, "quit");
#if XRCORE_PROFILER == PROFILER_OPTICK
	CMD1(CCC_ProfCapture, "prof_capture");
#endif
	CMD1(CCC_Start, "start");
	CMD1(CCC_Disconnect, "disconnect");
	CMD1(CCC_SaveCFG, "cfg_save");
	CMD1(CCC_LoadCFG, "cfg_load");
	CMD1(CCC_DumpCVars, "dump_cvar");
        CMD4(CCC_Integer, "dump_cvar_enable", &dump_cvar_enable, 0, 1);
	CMD1(CCC_RenderDocCapture, "rdoc_capture");
	CMD1(CCC_RenderDocOpen, "rdoc_open");
	CMD1(CCC_RenderDocOverlay, "rdoc_overlay");

	CMD3(CCC_Mask, "mt_particles", &psDeviceFlags, mtParticles);
	// Update the particle systems on several cores (0 = one by one, as before). On by default since V1.8.1
	CMD4(CCC_Integer, "mt_particles_split", &mt_particles_split, 0, 1);
	// Who hears the sounds (mt_hearing) is worked out beside the start of the frame, before the game thread runs (0 = by the game thread)
	extern int g_mt_hearing_ahead;
	CMD4(CCC_Integer, "mt_hearing_ahead", &g_mt_hearing_ahead, 0, 1);
	// Who hears the sounds of a frame, on several cores (0 = one sound after the other), 2: and what they make
	// of them, 3: without those too quiet for a listener
	extern int g_mt_hearing;
	CMD4(CCC_Integer, "mt_hearing", &g_mt_hearing, 0, 3);
	// Threads that need the poses of the same bodies share them out instead of waiting for each other
	CMD4(CCC_Integer, "mt_bones_no_wait", &mt_bones_no_wait, 0, 1);

#ifdef DEBUG
    CMD1(CCC_MotionsStat, "stat_motions");
    CMD1(CCC_TexturesStat, "stat_textures");
#endif // DEBUG

#ifdef DEBUG_MEMORY_MANAGER
    CMD1(CCC_MemStat, "dbg_mem_dump");
    CMD1(CCC_DbgMemCheck, "dbg_mem_check");
#endif // DEBUG_MEMORY_MANAGER

#ifdef DEBUG

    CMD1(CCC_DbgStrCheck, "dbg_str_check");
    CMD1(CCC_DbgStrDump, "dbg_str_dump");

    CMD3(CCC_Mask, "mt_sound", &psDeviceFlags, mtSound);
    CMD3(CCC_Mask, "mt_physics", &psDeviceFlags, mtPhysics);
    CMD3(CCC_Mask, "mt_network", &psDeviceFlags, mtNetwork);

    // Events
    CMD1(CCC_E_Dump, "e_list");
    CMD1(CCC_E_Signal, "e_signal");

    CMD3(CCC_Mask, "rs_wireframe", &psDeviceFlags, rsWireframe);
    CMD3(CCC_Mask, "rs_clear_bb", &psDeviceFlags, rsClearBB);
    CMD3(CCC_Mask, "rs_occlusion", &psDeviceFlags, rsOcclusion);

    CMD3(CCC_Mask, "rs_detail", &psDeviceFlags, rsDetails);
    //CMD4(CCC_Float, "r__dtex_range", &r__dtex_range, 5, 175 );

    // CMD3(CCC_Mask, "rs_constant_fps", &psDeviceFlags, rsConstantFPS );
    CMD3(CCC_Mask, "rs_render_statics", &psDeviceFlags, rsDrawStatic);
    CMD3(CCC_Mask, "rs_render_dynamics", &psDeviceFlags, rsDrawDynamic);
#endif

	CMD3(CCC_Mask, "rs_render_portals", &psDeviceFlags, rsDrawPortals);

	// bone damage modifier
	CMD4(CCC_Float, "g_hit_pwr_modif", &hit_modifier, .5f, 3.f);

	CMD4(CCC_Float, "g_dispersion_base", &g_dispersion_base, 0.0f, 5.0f);
	CMD4(CCC_Float, "g_dispersion_factor", &g_dispersion_factor, 0.1f, 10.0f);
	CMD4(CCC_Integer, "g_ai_unlimited_ammo", &g_ai_unlimited_ammo, 0, 1);

	// Render device states
	CMD4(CCC_Integer, "r__supersample", &ps_r__Supersample, 1, 4);

    CMD4(CCC_Integer, "r_wallmarks_static", &r_wallmarks_static, 0, 1);
    CMD4(CCC_Integer, "r_wallmarks_dynamic", &r_wallmarks_dynamic, 0, 1);
    CMD4(CCC_Float, "r_wallmarks_ssa_k", &r_wallmarks_ssa_k, 0.25f, 10.f);

	CMD4(CCC_Float, "r2_sunshafts_min", &ps_r2_sun_shafts_min, 0.0, 0.5);
	CMD4(CCC_Float, "r2_sunshafts_value", &ps_r2_sun_shafts_value, 0.5, 2.0);

	CMD3(CCC_Mask, "rs_v_sync", &psDeviceFlags, rsVSync);
	// CMD3(CCC_Mask, "rs_disable_objects_as_crows",&psDeviceFlags, rsDisableObjectsAsCrows );
	CMD1(CCC_Screenmode, "rs_screenmode");
	CMD3(CCC_Mask, "rs_stats", &psDeviceFlags, rsStatistic);
	CMD4(CCC_Float, "rs_vis_distance", &psVisDistance, 0.4f, 1.5f);

	CMD3(CCC_Mask, "rs_cam_pos", &psDeviceFlags, rsCameraPos);
#ifdef DEBUG
    CMD3(CCC_Mask, "rs_occ_draw", &psDeviceFlags, rsOcclusionDraw);
    CMD3(CCC_Mask, "rs_occ_stats", &psDeviceFlags, rsOcclusionStats);
    //CMD4(CCC_Integer, "rs_skeleton_update", &psSkeletonUpdate, 2, 128 );
#endif // DEBUG

	CMD2(CCC_Gamma, "rs_c_gamma", &ps_gamma);
	CMD2(CCC_Gamma, "rs_c_brightness", &ps_brightness);
	CMD2(CCC_Gamma, "rs_c_contrast", &ps_contrast);
	// CMD4(CCC_Integer, "rs_vb_size", &rsDVB_Size, 32, 4096);
	// CMD4(CCC_Integer, "rs_ib_size", &rsDIB_Size, 32, 4096);

	// Texture manager
	CMD4(CCC_Integer, "texture_lod", &psTextureLOD, 0, 4);
	//CMD4(CCC_Integer, "net_dedicated_sleep", &psNET_DedicatedSleep, 0, 64);

	// General video control
	CMD1(CCC_VidMode, "vid_mode");
#ifndef DEDICATED_SERVER
	CMD1(CCC_VidMonitor, "vid_monitor");
#endif

#ifdef DEBUG
    CMD3(CCC_Token, "vid_bpp", &psCurrentBPP, vid_bpp_token);
#endif // DEBUG

	CMD1(CCC_PART_Export, "part_export");
	CMD1(CCC_PART_Import, "part_import");

	CMD1(CCC_VID_Reset, "vid_restart");
	CMD4(CCC_Integer, "g_loading_screen_early", &psLoadingScreenEarly, 0, 1);
	CMD4(CCC_Integer, "rain_wrap", &ps_rain_wrap, 0, 1); // see Rain.cpp

	// Sound
	CMD2(CCC_Float, "snd_volume_eff", &psSoundVEffects);
	CMD2(CCC_Float, "snd_volume_music", &psSoundVMusic);
	CMD1(CCC_SND_Restart, "snd_restart");
	CMD3(CCC_Mask, "snd_acceleration", &psSoundFlags, ss_Hardware);
	CMD3(CCC_Mask, "snd_efx", &psSoundFlags, ss_EFX);
	CMD4(CCC_Float, "snd_efx_environment_change_time", &snd_efx_environment_change_time, 0.f, 3.f);
	CMD4(CCC_Integer, "snd_targets", &psSoundTargets, 32, 1024);
	CMD4(CCC_Integer, "snd_cache_size", &psSoundCacheSizeMB, 8, 1024); // MB, with snd_restart
	CMD4(CCC_Integer, "snd_cache_on_demand", &psSoundCacheOnDemand, 0, 1); // with snd_restart, see SoundRender_Cache.cpp
	CMD4(CCC_Integer, "snd_occlusion_budget", &psSoundOcclusionBudget, 0, 1);
	CMD4(CCC_Integer, "snd_decode_budget", &psSoundDecodeBudget, 0, 10);
	CMD4(CCC_Integer, "snd_batch_updates", &psSoundBatchUpdates, 0, 1); // OpenAL gets the changes of one update together
	CMD4(CCC_Integer, "snd_mt_update", &psSoundMTUpdate, 0, 1); // the sound update as a task beside the game thread

	// Distance based delay power
	CMD4(CCC_Float, "snd_distance_based_delay_power", &soundSmoothingParams::distanceBasedDelayPower, 0.f, 2.f);
	CMD4(CCC_Float, "snd_distance_based_delay_min_distance", &soundSmoothingParams::distanceBasedDelayMinDistance, 15.f, 100.f);

	// Pitch variation power
	CMD4(CCC_Float, "snd_pitch_variation_power", &soundSmoothingParams::pitchVariationPower, 0.f, 4.f);

	// Doppler effect power
	CMD4(CCC_Float, "snd_doppler_power", &soundSmoothingParams::power, 0.f, 5.f);
	CMD4(CCC_SoundParamsSmoothing, "snd_doppler_smoothing", &soundSmoothingParams::steps, 1, 100);

    // EFX Reverb overwrite
    CMD4(CCC_Integer, "snd_efx_reverb_overwrite", &reverb_overwrite, FALSE, TRUE);

    CMD4(CCC_Float, "snd_efx_reverb_overwrite_density", &psReverbDensity, 0.f, 1.f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_diffusion", &psReverbDiffusion, 0.f, 1.f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_gain", &psReverbGain, 0.f, 1.f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_gain_hf", &psReverbGainHF, 0.f, 1.f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_gain_lf", &psReverbGainLF, 0.f, 1.f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_decay_time", &psReverbDecayTime, 0.1f, 20.f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_decay_hf_ratio", &psReverbDecayHFRatio, 0.1f, 20.f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_decay_lf_ratio", &psReverbDecayLFRatio, 0.1f, 20.f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_reflections_gain", &psReverbReflectionsGain, 0.f, 3.16f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_reflections_delay", &psReverbReflectionsDelay, 0.f, 0.3f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_late_reverb_gain", &psReverbLateReverbGain, 0.f, 10.f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_late_reverb_delay", &psReverbLateReverbDelay, 0.f, 0.1f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_echo_time", &psReverbEchoTime, 0.075f, 0.25f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_echo_depth", &psReverbEchoDepth, 0.f, 1.f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_modulation_time", &psReverbModulationTime, 0.04f, 4.f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_modulation_depth", &psReverbModulationDepth, 0.f, 1.f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_air_absorption_gain_hf", &psReverbAirAbsorptionGainHF, 0.892f, 1.f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_hf_reference", &psReverbHFReference, 1000.f, 20000.f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_lf_reference", &psReverbLFReference, 20.f, 1000.f);
    CMD4(CCC_Float, "snd_efx_reverb_overwrite_room_rolloff_factor", &psReverbRoomRolloffFactor, 0.f, 10.f);
    CMD4(CCC_Integer, "snd_efx_reverb_overwrite_decay_hf_limit", &psReverbDecayHFLimit, FALSE, TRUE);

#ifdef DEBUG
    CMD3(CCC_Mask, "snd_stats", &g_stats_flags, st_sound);
    CMD3(CCC_Mask, "snd_stats_min_dist", &g_stats_flags, st_sound_min_dist);
    CMD3(CCC_Mask, "snd_stats_max_dist", &g_stats_flags, st_sound_max_dist);
    CMD3(CCC_Mask, "snd_stats_ai_dist", &g_stats_flags, st_sound_ai_dist);
    CMD3(CCC_Mask, "snd_stats_info_name", &g_stats_flags, st_sound_info_name);
    CMD3(CCC_Mask, "snd_stats_info_object", &g_stats_flags, st_sound_info_object);

    CMD4(CCC_Integer, "error_line_count", &g_ErrorLineCount, 6, 1024);
#endif // DEBUG

	// Mouse
	CMD3(CCC_Mask, "mouse_invert", &psMouseInvert, 1);
	psMouseSens = 0.12f;
	CMD4(CCC_Float, "mouse_sens", &psMouseSens, 0.001f, 0.6f);

	// demonized: vertical mouse sens
	psMouseSensVerticalK = 1.0f;
	CMD4(CCC_Float, "mouse_sens_vertical", &psMouseSensVerticalK, 0.1f, 3.0f);

	// Camera
	CMD2(CCC_Float, "cam_inert", &psCamInert);
	CMD2(CCC_Float, "cam_slide_inert", &psCamSlideInert);

	CMD1(CCC_r2, "renderer");

#ifndef DEDICATED_SERVER
	CMD1(CCC_soundDevice, "snd_device");
#endif
	//psSoundRolloff = pSettings->r_float ("sound","rolloff"); clamp(psSoundRolloff, EPS_S, 2.f);
	psSoundOcclusionScale = pSettings->r_float("sound", "occlusion_scale");
	clamp(psSoundOcclusionScale, 0.1f, .5f);

	extern int g_Dump_Export_Obj;
	extern int g_Dump_Import_Obj;
	//CMD4(CCC_Integer, "net_dbg_dump_export_obj", &g_Dump_Export_Obj, 0, 1);
	//CMD4(CCC_Integer, "net_dbg_dump_import_obj", &g_Dump_Import_Obj, 0, 1);

#ifdef DEBUG
    CMD1(CCC_DumpOpenFiles, "dump_open_files");
#endif

	//CMD1(CCC_ExclusiveMode, "input_exclusive_mode");

	extern int g_svTextConsoleUpdateRate;
	//CMD4(CCC_Integer, "sv_console_update_rate", &g_svTextConsoleUpdateRate, 1, 100);

	extern int g_svDedicateServerUpdateReate;
	//CMD4(CCC_Integer, "sv_dedicated_server_update_rate", &g_svDedicateServerUpdateReate, 1, 1000);

	CMD1(CCC_HideConsole, "hide");

	CMD4(CCC_Integer, "r__framelimit", &ps_framelimiter, 0, 500);
	CMD4(CCC_Integer, "r__framelimit_sleep", &ps_framelimiter_sleep, 0, 1);
	// Others are told to forget an object whose model changes only if they can have seen it (0 = always)
	// Files that earlier sessions opened in the middle of play are opened ahead by a thread beside the game (0 = off)
	CMD4(CCC_Integer, "files_warm_list", &files_warm::on, 0, 1);
	extern int ps_reflex_sleep_first;
	CMD4(CCC_Integer, "reflex_sleep_first", &ps_reflex_sleep_first, 0, 1);
	extern ENGINE_API int g_vision_forget_known_only;
	CMD4(CCC_Integer, "vision_forget_known_only", &g_vision_forget_known_only, 0, 1);
	CMD3(CCC_Mask, "rs_refresh_60hz", &psDeviceFlags, rsRefresh60hz);
	CMD3(CCC_Mask, "dbg_ph_shapes", &psDeviceFlags2, rsDBGDrawPHShapes);
	CMD3(CCC_Mask, "dbg_ph_bones", &psDeviceFlags2, rsDBGDrawPHBones);
	CMD3(CCC_Mask, "dbg_vis_boxes", &psDeviceFlags2, rsDBGDrawVisBoxes);
	CMD3(CCC_Mask, "dbg_attachment_cforms", &psDeviceFlags2, rsDBGDrawAttCForms);
	CMD2(CCC_Color, "g_crosshair_color", &g_crosshair_color);
	CMD4(CCC_Float, "mouse_sens_aim", &g_AimLookFactor, 0.01f, 5.0f);

	if (Core.ParamsData.test(ECoreParams::dbgdev))
		CMD4(CCC_Float, "g_freelook_z_offset_factor", &g_freelook_z_offset, -3.f, 3.f);

	CMD4(CCC_Float, "g_ironsights_zoom_factor", &g_ironsights_factor, 1.f, 2.f);
	CMD4(CCC_Vector3, "ssfx_wetness_multiplier", &ssfx_wetness_multiplier, Fvector3().set(0.1f, 0.1f, 0.0f), Fvector3().set(20.0f, 20.0f, 0.0f));

	// - CrookR
	CMD2(CCC_Float, "scope_blur_outer", &scope_outerblur);
	CMD2(CCC_Float, "scope_blur_inner", &scope_innerblur);
	CMD2(CCC_ScopeFactor, "scope_factor", &scope_scrollpower);
	CMD2(CCC_Float, "scope_brightness", &scope_brightness);

	CMD2(CCC_Float, "scope_fog_interp", &scope_fog_interp);
	CMD4(CCC_Float, "scope_fog_travel", &scope_fog_travel, 0.f, 5.f);
	CMD4(CCC_Float, "scope_fog_swayAim", &scope_fog_attack, -999.f, 999.f);
	CMD4(CCC_Float, "scope_fog_swayMove", &scope_fog_mattack, -999.f, 999.f);
	//CMD4(CCC_Float, "scope_drift_amount", &scope_drift_amount, -999.f, 999.f);

	CMD2(CCC_Float, "scope_ca", &scope_ca);
	CMD4(CCC_Float, "scope_radius", &scope_radius, 0, 2);
	CMD4(CCC_Float, "scope_fog_radius", &scope_fog_radius, 0, 1000);
	CMD4(CCC_Float, "scope_fog_sharp", &scope_fog_sharp, 0, 1000);
	CMD2(CCC_Integer, "scope_2dtexactive", &scope_2dtexactive);
	CMD1(CCC_Editor, "rs_editor");
	CMD1(CCC_EnvModsReload, "env_mods_reload");
#ifdef DEBUG
    extern BOOL debug_destroy;
    CMD4(CCC_Integer, "debug_destroy", &debug_destroy, FALSE, TRUE);
#endif
};
