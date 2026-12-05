#pragma once
#include <cstdint>

#if __has_include(<SDL2/SDL.h>)
#include <SDL2/SDL.h>
#elif __has_include(<SDL.h>)
#include <SDL.h>
#else
extern "C" {
typedef std::uint8_t Uint8; typedef std::uint16_t Uint16; typedef std::uint32_t Uint32;
typedef std::int16_t Sint16; typedef std::int32_t Sint32; typedef std::int64_t Sint64; typedef Sint32 SDL_Keycode;
typedef Sint32 SDL_Scancode; typedef Sint32 SDL_JoystickID;
typedef Sint64 SDL_TouchID; typedef Sint64 SDL_FingerID;
typedef Uint32 SDL_AudioDeviceID; typedef Uint16 SDL_AudioFormat;
typedef int SDL_GameControllerAxis;
typedef int SDL_GameControllerButton;
struct SDL_Window; struct SDL_Renderer; struct SDL_Texture;
struct _SDL_GameController; typedef struct _SDL_GameController SDL_GameController;
struct _SDL_Joystick; typedef struct _SDL_Joystick SDL_Joystick;
struct SDL_Rect { int x,y,w,h; };
struct SDL_AudioSpec { int freq; SDL_AudioFormat format; Uint8 channels; Uint8 silence; Uint16 samples; Uint16 padding; Uint32 size; void (*callback)(void*,Uint8*,int); void* userdata; };
struct SDL_Keysym { SDL_Scancode scancode; SDL_Keycode sym; Uint16 mod; Uint32 unused; };
struct SDL_KeyboardEvent { Uint32 type,timestamp,windowID; Uint8 state,repeat,padding2,padding3; SDL_Keysym keysym; };
struct SDL_MouseMotionEvent { Uint32 type,timestamp,windowID,which,state; Sint32 x,y,xrel,yrel; };
struct SDL_MouseButtonEvent { Uint32 type,timestamp,windowID,which; Uint8 button,state,clicks,padding1; Sint32 x,y; };
struct SDL_WindowEvent { Uint32 type,timestamp,windowID; Uint8 event,padding1,padding2,padding3; Sint32 data1,data2; };
struct SDL_ControllerButtonEvent { Uint32 type,timestamp; SDL_JoystickID which; Uint8 button,state,padding1,padding2; };
struct SDL_ControllerDeviceEvent { Uint32 type,timestamp; Sint32 which; };
struct SDL_TouchFingerEvent { Uint32 type,timestamp; SDL_TouchID touchId; SDL_FingerID fingerId; float x,y,dx,dy; Uint32 windowID; };
struct SDL_QuitEvent { Uint32 type,timestamp; };
union SDL_Event { Uint32 type; SDL_KeyboardEvent key; SDL_MouseMotionEvent motion; SDL_MouseButtonEvent button; SDL_WindowEvent window; SDL_ControllerButtonEvent cbutton; SDL_ControllerDeviceEvent cdevice; SDL_TouchFingerEvent tfinger; SDL_QuitEvent quit; Uint8 padding[56]; };
int SDL_Init(Uint32); int SDL_InitSubSystem(Uint32); void SDL_Quit(void); const char* SDL_GetError(void);
int SDL_setenv(const char*, const char*, int);
SDL_AudioDeviceID SDL_OpenAudioDevice(const char*,int,const SDL_AudioSpec*,SDL_AudioSpec*,int);
void SDL_CloseAudioDevice(SDL_AudioDeviceID); void SDL_PauseAudioDevice(SDL_AudioDeviceID,int);
int SDL_QueueAudio(SDL_AudioDeviceID,const void*,Uint32); Uint32 SDL_GetQueuedAudioSize(SDL_AudioDeviceID); void SDL_ClearQueuedAudio(SDL_AudioDeviceID);
SDL_Window* SDL_CreateWindow(const char*,int,int,int,int,Uint32); void SDL_DestroyWindow(SDL_Window*);
SDL_Renderer* SDL_CreateRenderer(SDL_Window*,int,Uint32); void SDL_DestroyRenderer(SDL_Renderer*);
SDL_Texture* SDL_CreateTexture(SDL_Renderer*,Uint32,int,int,int); void SDL_DestroyTexture(SDL_Texture*);
int SDL_UpdateTexture(SDL_Texture*,const SDL_Rect*,const void*,int); int SDL_RenderSetLogicalSize(SDL_Renderer*,int,int);
int SDL_SetRenderDrawColor(SDL_Renderer*,Uint8,Uint8,Uint8,Uint8); int SDL_RenderClear(SDL_Renderer*);
int SDL_RenderCopy(SDL_Renderer*,SDL_Texture*,const SDL_Rect*,const SDL_Rect*); void SDL_RenderPresent(SDL_Renderer*);
int SDL_RenderFillRect(SDL_Renderer*,const SDL_Rect*); int SDL_RenderFillRects(SDL_Renderer*,const SDL_Rect*,int); int SDL_RenderDrawRect(SDL_Renderer*,const SDL_Rect*);
int SDL_PollEvent(SDL_Event*); void SDL_Delay(Uint32); void SDL_GetWindowSize(SDL_Window*,int*,int*);
int SDL_ShowCursor(int);
SDL_Window* SDL_GetMouseFocus(void);
Uint32 SDL_GetMouseState(int*, int*);
void SDL_RenderWindowToLogical(SDL_Renderer*, int, int, float*, float*);
int SDL_NumJoysticks(void); int SDL_IsGameController(int); SDL_GameController* SDL_GameControllerOpen(int);
void SDL_GameControllerClose(SDL_GameController*); void SDL_GameControllerUpdate(void); Uint8 SDL_GameControllerGetButton(SDL_GameController*,SDL_GameControllerButton); SDL_Joystick* SDL_GameControllerGetJoystick(SDL_GameController*);
SDL_JoystickID SDL_JoystickInstanceID(SDL_Joystick*);
int SDL_GameControllerAddMapping(const char*);
int SDL_GameControllerEventState(int);
int SDL_JoystickEventState(int);
Sint16 SDL_GameControllerGetAxis(SDL_GameController*,int);
}
constexpr Uint32 SDL_INIT_AUDIO=0x10u, SDL_INIT_VIDEO=0x20u, SDL_INIT_JOYSTICK=0x200u, SDL_INIT_GAMECONTROLLER=0x2000u;
constexpr int SDL_ENABLE=1;
constexpr Uint32 SDL_QUIT=0x100u, SDL_WINDOWEVENT=0x200u, SDL_KEYDOWN=0x300u, SDL_KEYUP=0x301u, SDL_MOUSEMOTION=0x400u, SDL_MOUSEBUTTONDOWN=0x401u, SDL_MOUSEBUTTONUP=0x402u;
constexpr Uint8 SDL_WINDOWEVENT_FOCUS_LOST=13;
constexpr Uint32 SDL_FINGERDOWN=0x700u;
constexpr Uint32 SDL_TOUCH_MOUSEID=static_cast<Uint32>(-1);
constexpr Uint32 SDL_CONTROLLERDEVICEADDED=0x650u, SDL_CONTROLLERDEVICEREMOVED=0x651u, SDL_CONTROLLERBUTTONDOWN=0x653u, SDL_CONTROLLERBUTTONUP=0x654u;
constexpr Uint32 SDL_WINDOW_SHOWN=0x4u, SDL_WINDOW_RESIZABLE=0x20u, SDL_WINDOW_FULLSCREEN_DESKTOP=0x1001u;
constexpr int SDL_WINDOWPOS_CENTERED=0x2FFF0000;
constexpr Uint32 SDL_RENDERER_SOFTWARE=0x1u, SDL_RENDERER_ACCELERATED=0x2u, SDL_RENDERER_PRESENTVSYNC=0x4u;
constexpr int SDL_TEXTUREACCESS_STREAMING=1;
constexpr Uint32 SDL_PIXELFORMAT_RGBA32=0x16762004u;
constexpr SDL_AudioFormat AUDIO_S16SYS=0x8010u;
constexpr Uint8 SDL_BUTTON_LEFT=1, SDL_BUTTON_RIGHT=3;
constexpr SDL_Keycode SDLK_RETURN='\r', SDLK_ESCAPE=27;
constexpr SDL_Keycode SDLK_TAB='\t', SDLK_SPACE=' ';
constexpr SDL_Keycode SDLK_INSERT=(1<<30)|73, SDLK_DELETE=(1<<30)|76;
constexpr SDL_Keycode SDLK_PAUSE=(1<<30)|72;
constexpr SDL_Keycode SDLK_LSHIFT=(1<<30)|225, SDLK_RSHIFT=(1<<30)|229;
constexpr SDL_Keycode SDLK_KP_ENTER=(1<<30)|88;
constexpr SDL_Keycode SDLK_KP_0=(1<<30)|98, SDLK_KP_1=(1<<30)|89;
constexpr SDL_Keycode SDLK_KP_2=(1<<30)|90, SDLK_KP_4=(1<<30)|92;
constexpr SDL_Keycode SDLK_KP_3=(1<<30)|91, SDLK_KP_5=(1<<30)|93;
constexpr SDL_Keycode SDLK_KP_7=(1<<30)|95, SDLK_KP_9=(1<<30)|97;
constexpr SDL_Keycode SDLK_KP_6=(1<<30)|94, SDLK_KP_8=(1<<30)|96;
constexpr SDL_Keycode SDLK_KP_PLUS=(1<<30)|87;
constexpr SDL_Keycode SDLK_PAGEUP=(1<<30)|75, SDLK_PAGEDOWN=(1<<30)|78;
constexpr SDL_Keycode SDLK_HOME=(1<<30)|74, SDLK_HELP=(1<<30)|117;
constexpr SDL_Keycode SDLK_PLUS='+';
constexpr SDL_Keycode SDLK_RIGHT=(1<<30)|79, SDLK_LEFT=(1<<30)|80, SDLK_DOWN=(1<<30)|81, SDLK_UP=(1<<30)|82;
constexpr SDL_Keycode SDLK_END=(1<<30)|77;
constexpr SDL_Keycode SDLK_F3=(1<<30)|60;
constexpr SDL_Keycode SDLK_F9=(1<<30)|66;
constexpr SDL_Keycode SDLK_KP_DIVIDE=(1<<30)|84;
enum {
    SDL_CONTROLLER_BUTTON_A=0, SDL_CONTROLLER_BUTTON_B=1,
    SDL_CONTROLLER_BUTTON_X=2, SDL_CONTROLLER_BUTTON_Y=3,
    SDL_CONTROLLER_BUTTON_BACK=4, SDL_CONTROLLER_BUTTON_GUIDE=5,
    SDL_CONTROLLER_BUTTON_START=6, SDL_CONTROLLER_BUTTON_LEFTSTICK=7,
    SDL_CONTROLLER_BUTTON_RIGHTSTICK=8, SDL_CONTROLLER_BUTTON_LEFTSHOULDER=9,
    SDL_CONTROLLER_BUTTON_RIGHTSHOULDER=10, SDL_CONTROLLER_BUTTON_DPAD_UP=11,
    SDL_CONTROLLER_BUTTON_DPAD_DOWN=12, SDL_CONTROLLER_BUTTON_DPAD_LEFT=13,
    SDL_CONTROLLER_BUTTON_DPAD_RIGHT=14, SDL_CONTROLLER_BUTTON_MAX=21
};
enum { SDL_CONTROLLER_AXIS_LEFTX=0, SDL_CONTROLLER_AXIS_LEFTY=1,
       SDL_CONTROLLER_AXIS_RIGHTX=2, SDL_CONTROLLER_AXIS_RIGHTY=3,
       SDL_CONTROLLER_AXIS_TRIGGERLEFT=4, SDL_CONTROLLER_AXIS_TRIGGERRIGHT=5 };
#endif
