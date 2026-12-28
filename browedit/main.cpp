// The program's entry point, apart from the BrowEdit class so the tests can link the
// editor's code without a second main() (docs/adr/0017-editor-library.md).
#include "BrowEdit.h"
#include "Version.h"
#ifdef _WIN32
	#include <BugTrap.h>
#else
	#include <browedit/platform/CrashHandler.h>
#endif

#include <iostream>

#include <browedit/util/Console.h>

#define Q(x) #x
#define QUOTE(x) Q(x)


#ifdef _WIN32
	#include <Windows.h> //to remove ugly warning :(

	extern "C" __declspec(dllexport) DWORD NvOptimusEnablement = 0x00000001;
	extern "C" __declspec(dllexport) DWORD AmdPowerXpressRequestHighPerformance = 0x00000001;
#endif

#if defined(_WIN32) && !defined(_DEBUG)
#pragma comment(lib, "BugTrap-x64.lib") // Link to ANSI DLL
#endif


static void SetupExceptionHandler()
{
#ifndef _WIN32
	platform::installCrashHandler("V3." QUOTE(VERSION));
#else
	BT_InstallSehFilter();
	BT_SetAppName("Browedit");
	BT_SetAppVersion("V3." QUOTE(VERSION));
	BT_SetFlags(BTF_DETAILEDMODE | BTF_SCREENCAPTURE);
	BT_SetSupportURL("https://discord.gg/bQaj5dKtbV");
#endif
}

static void usage()
{
	std::cout << "Usage: browedit3 [--remote [--remote-socket <path>]]\n"
		"  --remote                 accept remote commands on a local socket (docs/RemoteCommands.md)\n"
		"  --remote-socket <path>   where to listen (default: $XDG_RUNTIME_DIR/browedit3/remote.sock)\n";
}

int main(int argc, char** argv)
{
	BrowEdit editor;
	for (int i = 1; i < argc; i++)
	{
		std::string arg = argv[i];
		if (arg == "--remote")
			editor.remoteEnabled = true;
		else if (arg == "--remote-socket" && i + 1 < argc)
			editor.remoteSocketPath = argv[++i];
		else if (arg == "--help" || arg == "-h")
		{
			usage();
			return 0;
		}
		else
		{
			std::cerr << "Unknown argument: " << arg << "\n";
			usage();
			return 1;
		}
	}

#ifndef _DEBUG
	SetupExceptionHandler();
#endif

	ConsoleInject consoleInjector;

	std::cout << R"V0G0N(                                  ';cllllllc:,                                  
                                ,lodddddddddddoc,                               
                               cdddddddddddoddddo:                              
                              :dddddddddodxOO0000x:                             
       ;:looooolc;'        '',:oddddddodxOXNNNNNNXd'                            
     :odddddddddddoc' ,;:clooooddddddlcc:o0NNNNNNXo                             
   'ldddddddddddddddlclodddddddddddddooc:lxKXNNNKd'                             
  'lddddddddddddddddooddddddddddddddddddddodxO0k:                               
  :ddddodxxxxxdoodOK0kdddddddddddddddddddddddo:                       ';:'      
  ldddkOKXXXXOddOXWMMWX0kxdddddddddddddddolllol'                 ';coxO0d,      
  cod0XNNNNNNKOkXMMMMMMMWNX0Oxddddddddo;'','  ,:'              ':dk0KKkc        
  ,lOXNNNNNNNNKKWMMMMMMMMMMMMWXK0Okxxd;,cxXKd  ';'          ',;;::o0Ol'         
    l0NNNNNNNX0NMMMMMMWNKKXWMMMMMMWWNXocxKMMXc;odd:      ',;;;:;;;:c,           
     ,lxO000OxOWMMMMW0l,;cooxXMMMMMMMMXd:coo; 'xXN0l  ',;;;:::;;,               
          '' 'xWMMMWk  :KWWKllXMMMMMMMMWN0oc:co0XOdl:;;;;:;;;,'                 
              xMMMMXl  xMMMWd,OMMMMWXXNMMMMMMWXOdc;;;:::;;,'                    
              dWMMMXl;:cokxl ;KMMMMN0KWMMMWXOdl:;;;::::,'                       
              lNMMMWKXX:    cKMMMMMMMMMMMMWOc:c::cloo:                          
              :XWWWWWWXOxxOXWMMMMMMMMN0OOkxl:cc::dOOx,                          
               xXXXXXXXNMMMMMMMWNNWX0dc::::cc::cdOOx;                           
               ,OWMWNXKXXXNNMWNOooolc:::::::cokKWNk,                            
                'lkOKXX0kOOkkxlc::::::;::cokKNMMMWKl'                           
                ;dOKWMNOOOxl;;:::::;;:lxk0NWMMMMMMMW0l                          
               c0NWMMNOool:;;:::;;:cd0NWMMMMMMMMMMMMMWO:                        
           ';:xNMMN0xo:;;;:::;;;cdOXWMMMMMMMMMMMMMMMMMWOdo;                     
          'dOO0X0xo:;;;:::;;;:okKWMMMMMMMMMMMMMMMMMMMWKOKO:                     
           ckxlooc;;::::;;:okKNMMMMMMMMMMMMMMMMMMMMMMXOOx;                      
           'll::c::::;;;:oxO0OOkkkkkkkxxxxddddxxkOOkxl:;                        
         ,:clc::::;;;,   ''                                                     
      ',;c:::::;;;,'                                                            
   ;llc;;:::;;;,'                                                               
  l0Okko:;;;,'                                                                  
  :xlcOk:,'                        Borf's Ragnarok Online World Editor, v3
   ,clo:                                                                        


)V0G0N" << std::endl;

	editor.run();
}
