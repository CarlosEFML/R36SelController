/*
 * R36S USB Controller Selector - SDL2 / C99
 * Build: gcc -std=c99 -O2 -Wall -Wextra main.c -o usb-selector $(sdl2-config --cflags --libs)
 * stdout: selected VID/PID only; diagnostics go to stderr.
 * SDL >= 2.0.6 required for vendor/product IDs.
 */
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <ctype.h>
#include <string.h>

#if !SDL_VERSION_ATLEAST(2,0,6)
#error SDL2 2.0.6 or newer is required
#endif

#define SCREEN_W 320
#define SCREEN_H 240
#define MAX_DEVICES 64
#define ROW_H 39
#define VISIBLE_ROWS 4
#define DEADZONE 16000
#define REPEAT_MS 180
#define INITIAL_REPEAT_MS 350

typedef struct {
    char name[128];
    Uint16 vid, pid;
    int index;
} Device;

typedef struct {
    SDL_Joystick *joy;
    SDL_GameController *pad;
    SDL_JoystickID instance;
    int hat_dir, axis_dir;
    Uint32 next_repeat;
} InputDevice;

static Device devices[MAX_DEVICES];
static InputDevice inputs[MAX_DEVICES];
static int device_count, input_count;
static SDL_Window *window;
static SDL_Renderer *renderer;

/* 5x7 bitmap glyphs, rendered inside 6x8 character cells. */
static const uint8_t letters[26][7] = {
 {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},
 {14,17,16,16,16,17,14},{30,17,17,17,17,17,30},
 {31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
 {14,17,16,23,17,17,15},{17,17,17,31,17,17,17},
 {14,4,4,4,4,4,14},{7,2,2,2,18,18,12},
 {17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
 {17,27,21,21,17,17,17},{17,25,21,19,17,17,17},
 {14,17,17,17,17,17,14},{30,17,17,30,16,16,16},
 {14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
 {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},
 {17,17,17,17,17,17,14},{17,17,17,17,17,10,4},
 {17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
 {17,17,10,4,4,4,4},{31,1,2,4,8,16,31}
};

static const uint8_t digits[10][7] = {
 {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},
 {14,17,1,2,4,8,31},{30,1,1,14,1,1,30},
 {2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
 {14,16,16,30,17,17,14},{31,1,2,4,8,8,8},
 {14,17,17,14,17,17,14},{14,17,17,15,1,1,14}
};

static uint8_t glyph_row(char c, int row) {
    c = (char)toupper((unsigned char)c);

    if (c >= 'A' && c <= 'Z') 
        return letters[c-'A'][row];

    if (c >= '0' && c <= '9') 
        return digits[c-'0'][row];

    switch (c) {
    case '-': return row==3 ? 14 : 0;
    case '_': return row==6 ? 31 : 0;
    case '.': return row==6 ? 4 : 0;
    case ':': return (row==2 || row==5) ? 4 : 0;
    case '/': return (uint8_t)(1 << (row*4/6));
    case '(': return (row==0 || row==6) ? 2 : 4;
    case ')': return (row==0 || row==6) ? 8 : 4;
    case '[': return (row==0 || row==6) ? 14 : 8;
    case ']': return (row==0 || row==6) ? 14 : 2;
    case '+': return row==3 ? 14 : ((row>=1 && row<=5) ? 4 : 0);
    case '?': { static const uint8_t q[7]={14,17,1,2,4,0,4}; return q[row]; }
    case '!': return (row<5 || row==6) ? 4 : 0;
    case '#': return (row==2 || row==4) ? 31 : 10;
    case '&': { static const uint8_t a[7]={12,18,20,8,21,18,13}; return a[row]; }
    case '\'': return row<2 ? 4 : 0;
    case ',': return row==6 ? 4 : (row==5 ? 4 : 0);
    case ' ': return 0;
    default: return row==3 ? 14 : 0;
    }
}

static void color(Uint8 r, Uint8 g, Uint8 b) {
    SDL_SetRenderDrawColor(renderer,r,g,b,255);
}

static void rect(int x,int y,int w,int h) {
    SDL_Rect r={x,y,w,h}; 
    SDL_RenderFillRect(renderer,&r);
}

static void outline(int x,int y,int w,int h) {
    SDL_Rect r={x,y,w,h}; 
    SDL_RenderDrawRect(renderer,&r);
}

static void text(int x,int y,const char *s,int scale,int max_chars) {
    for (int n=0; s[n] && n<max_chars; n++) {
        for (int row=0; row<7; row++) {
            uint8_t bits=glyph_row(s[n],row);
            for (int col=0; col<5; col++) {
                if (bits & (1u<<(4-col)))
                    rect(x+n*6*scale+col*scale,y+row*scale,scale,scale);
            }
        }
    }
}
static void close_inputs(void) {
    for (int i=0;i<input_count;i++) {
        if (inputs[i].pad) SDL_GameControllerClose(inputs[i].pad);
        else if (inputs[i].joy) SDL_JoystickClose(inputs[i].joy);
    }

    memset(inputs,0,sizeof(inputs));
    input_count=0;
}

static void scan_devices(void) {
    close_inputs();
    device_count=0;

    int count=SDL_NumJoysticks();
    for (int i=0;i<count && input_count<MAX_DEVICES;i++) {
        InputDevice *in=&inputs[input_count];

        if (SDL_IsGameController(i)) {
            in->pad=SDL_GameControllerOpen(i);
            if (in->pad) in->joy=SDL_GameControllerGetJoystick(in->pad);
        }

        if (!in->joy) in->joy=SDL_JoystickOpen(i);
        if (!in->joy) {
            fprintf(stderr,"Cannot open joystick %d: %s\n",i,SDL_GetError());
            continue;
        }

        in->instance=SDL_JoystickInstanceID(in->joy);
        input_count++;

        Uint16 vid=SDL_JoystickGetDeviceVendor(i);
        Uint16 pid=SDL_JoystickGetDeviceProduct(i);
        const char *name=SDL_JoystickNameForIndex(i);
        if (vid && pid && device_count<MAX_DEVICES) {
            Device *d=&devices[device_count++];
            snprintf(d->name,sizeof(d->name),"%s",name ? name : "Unknown controller");
            d->vid=vid; d->pid=pid; d->index=i;
        }
    }

    fprintf(stderr,"Detected %d joystick(s), %d with valid VID/PID.\n",count,device_count);
}

static void draw(int selected,int first) {
    char buf[160];
    color(15,23,32); SDL_RenderClear(renderer);
    color(33,48,64); rect(0,0,320,35);
    color(110,214,228); text(10,10,"CONTROLLER SELECTOR",2,24);
    color(150,170,185); text(10,43,"SELECT A CONTROLLER FOR THE GAME",1,50);

    int total=device_count+1;
    for (int r=0;r<VISIBLE_ROWS && first+r<total;r++) {
        int idx=first+r, y=58+r*ROW_H;
        int active=idx==selected;

        if (active) {
            color(42,83,103); rect(8,y,304,35);
            color(111,216,232); outline(8,y,304,35);
            color(111,216,232); text(13,y+8,">",2,1);
        } else { 
            color(24,35,46); rect(8,y,304,35); 
        }
        color(232,240,246);

        if (idx==device_count) {
            text(30,y+8,"USE ALL CONTROLLERS",1,46);
            color(150,170,185); text(30,y+22,"DO NOT SET A DEVICE FILTER",1,46);
        } else {
            snprintf(buf,sizeof(buf),"%d. %s",idx+1,devices[idx].name);
            text(30,y+6,buf,1,46);
            snprintf(buf,sizeof(buf),"VID: %04X  PID: %04X",devices[idx].vid,devices[idx].pid);
            color(150,190,204); text(30,y+21,buf,1,46);
        }
    }

    if (first>0) { 
        color(111,216,232); text(303,53,"^",1,1); 
    }

    if (first+VISIBLE_ROWS<total) { 
        color(111,216,232); text(303,215,"V",1,1); 
    }

    color(52,70,86); rect(8,219,304,1);
    color(93,190,129); text(10,228,"A/ENTER: SELECT",1,20);
    color(225,115,115); text(123,228,"B/ESC: CANCEL",1,17);

    snprintf(buf,sizeof(buf),"%d/%d",selected+1,total);
    color(160,177,190); text(280,228,buf,1,6);
    SDL_RenderPresent(renderer);
}

static InputDevice *find_input(SDL_JoystickID id) {
    for (int i=0;i<input_count;i++) {
        if (inputs[i].instance==id) 
            return &inputs[i];
    }

    return NULL;
}

static int hat_direction(Uint8 v) {
    if (v & SDL_HAT_UP) return -1;
    if (v & SDL_HAT_DOWN) return 1;

    return 0;
}

static int axis_direction(Sint16 v) {
    if (v < -DEADZONE) return -1;
    if (v > DEADZONE) return 1;

    return 0;
}

static void set_direction(InputDevice *in,int dir) {
    if (dir) in->next_repeat=SDL_GetTicks()+INITIAL_REPEAT_MS;
    else in->next_repeat=0;
}

int main(void) {
    int selected=0,first=0,running=1,confirmed=0,dirty=1;
    if (SDL_Init(SDL_INIT_VIDEO|SDL_INIT_JOYSTICK|SDL_INIT_GAMECONTROLLER)!=0) {
        fprintf(stderr,"SDL_Init: %s\n",SDL_GetError()); return 1;
    }

    window=SDL_CreateWindow("Controller Selector",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
                            640,480,SDL_WINDOW_SHOWN);
    if (!window) { 
        fprintf(stderr,"Window: %s\n",SDL_GetError()); SDL_Quit(); return 1; 
    }

    renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_ACCELERATED|SDL_RENDERER_PRESENTVSYNC);
    if (!renderer) renderer=SDL_CreateRenderer(window,-1,SDL_RENDERER_SOFTWARE);
    if (!renderer) { 
        fprintf(stderr,"Renderer: %s\n",SDL_GetError()); SDL_DestroyWindow(window); SDL_Quit(); return 1; 
    }

    SDL_RenderSetLogicalSize(renderer,SCREEN_W,SCREEN_H);
    SDL_JoystickEventState(SDL_ENABLE);
    SDL_GameControllerEventState(SDL_ENABLE);
    scan_devices();

    while (running) {
        SDL_Event e;
        int move=0,rescan=0;

        while (SDL_PollEvent(&e)) {
            if (e.type==SDL_QUIT) { running=0; continue; }
            if (e.type==SDL_JOYDEVICEADDED || e.type==SDL_JOYDEVICEREMOVED) { rescan=1; continue; }
            if (e.type==SDL_KEYDOWN) {
                switch (e.key.keysym.sym) {
                case SDLK_UP: move=-1; break;
                case SDLK_DOWN: move=1; break;
                case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: case SDLK_z: confirmed=1; running=0; break;
                case SDLK_ESCAPE: case SDLK_BACKSPACE: case SDLK_x: running=0; break;
                default: break;
                }
            }

            InputDevice *in=NULL;
            if (e.type==SDL_CONTROLLERBUTTONDOWN) {
                in=find_input(e.cbutton.which);
                if (!in) continue;
                switch (e.cbutton.button) {
                case SDL_CONTROLLER_BUTTON_DPAD_UP: move=-1; break;
                case SDL_CONTROLLER_BUTTON_DPAD_DOWN: move=1; break;
                case SDL_CONTROLLER_BUTTON_A: confirmed=1; running=0; break;
                case SDL_CONTROLLER_BUTTON_B: running=0; break;
                default: break;
                }
            } else if (e.type==SDL_JOYBUTTONDOWN) {
                in=find_input(e.jbutton.which);
                if (!in || in->pad) continue;
                /* Raw fallback: common R36S mapping A=1, B=0. */
                if (e.jbutton.button==1) { confirmed=1; running=0; }
                else if (e.jbutton.button==0) running=0;
            } else if (e.type==SDL_JOYHATMOTION) {
                in=find_input(e.jhat.which);
                if (!in || e.jhat.hat!=0) continue;
                int d=hat_direction(e.jhat.value);
                if (d!=in->hat_dir) { in->hat_dir=d; set_direction(in,d); if (d) move=d; }
            } else if (e.type==SDL_JOYAXISMOTION) {
                in=find_input(e.jaxis.which);
                if (!in || e.jaxis.axis!=1) continue;
                int d=axis_direction(e.jaxis.value);
                if (d!=in->axis_dir) { in->axis_dir=d; set_direction(in,d); if (d) move=d; }
            }
        }
        if (!running) break;
        if (rescan) { scan_devices(); selected=0; first=0; dirty=1; }

        Uint32 now=SDL_GetTicks();
        if (!move) for (int i=0;i<input_count;i++) {
            InputDevice *in=&inputs[i];
            int d=in->hat_dir ? in->hat_dir : in->axis_dir;
            if (d && in->next_repeat && SDL_TICKS_PASSED(now,in->next_repeat)) {
                move=d; in->next_repeat=now+REPEAT_MS; break;
            }
        }

        if (move) {
            int total=device_count+1;
            selected=(selected+move+total)%total;
            if (selected<first) first=selected;
            if (selected>=first+VISIBLE_ROWS) first=selected-VISIBLE_ROWS+1;
            dirty=1;
        }

        if (dirty) { draw(selected,first); dirty=0; }
        SDL_Delay(8);
    }

    if (confirmed && selected<device_count)
        printf("0x%04x/0x%04x\n",(unsigned)devices[selected].vid,(unsigned)devices[selected].pid);

    fflush(stdout);
    close_inputs();
    SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window); SDL_Quit();
    
    return 0;
}
