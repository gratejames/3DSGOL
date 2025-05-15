#include <iostream>
#include <3ds.h>
#include <citro2d.h>

#define TS_WIDTH  400
#define TS_HEIGHT 240

#define BS_WIDTH  320
#define BS_HEIGHT 240

// #define term
// #define termtop

const u32 clear_color  = C2D_Color32(0x18, 0x18, 0x18, 0xFF);
const u32 hi_ui_color = C2D_Color32(0x10, 0xB0, 0xD0, 0xFF);
const u32 lo_ui_color = C2D_Color32(0x40, 0x60, 0x70, 0xFF);
const u32 cell_color = C2D_Color32(0xFF, 0xFF, 0xFF, 0xFF);
const u32 dead_color = C2D_Color32(0xFF, 0xFF, 0xFF, 0x00);

bool cursorMode = true; // true for drawing, false for erasing
bool cursorSwap = false; // if true, swap cursor mode

#ifndef termtop
C3D_RenderTarget* top;
C2D_Image upper_cell_img;
#endif
#ifndef term
C3D_RenderTarget* bottom;
C2D_Image lower_cell_img;
#endif

bool tex_2_front = false;

C3D_Tex* texture_1;
C3D_Tex* texture_2;

C3D_Tex* curtex(){
	return tex_2_front ? texture_2 : texture_1;
}
C3D_Tex* nexttex() {
	return tex_2_front ? texture_1 : texture_2;
}

int texwidth = 512;
int texheight = 256;

float scale = 16.0f;

float pan_x = 0;
float pan_y = 0;

const int repeat_delay = 2;

int pan_x_delay;
int pan_y_delay;

float dpad_magnitude = 0.25f;

touchPosition prevtouch;
touchPosition touch;

bool playing = false;
bool queueWipe = false;

void holdForExit() {
	std::cout << "Press start to exit" << std::endl;
	while (aptMainLoop()) {
		gspWaitForVBlank();
		hidScanInput();
		u32 kDown = hidKeysDown();
		if (kDown & KEY_START) break;
	}
	
	gfxExit();
}

void _pause() {
	std::cout << "Press start to continue" << std::endl;
	while (aptMainLoop()) {
		gspWaitForVBlank();
		hidScanInput();
		u32 kDown = hidKeysDown();
		if (kDown & KEY_START) break;
	}
}

u32 swizzle(int x, int y) {
	const u32 pos = ((((y >> 3) * (512 >> 3) + (x >> 3)) << 6) +
						((x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) |
						((x & 4) << 2) | ((y & 4) << 3))) * 4;
	return pos;
}

void writeColor(C3D_Tex* texture, int pos, u32 color) {
	((uint8_t *)texture->data)[pos + 0] = (color & 0xFF000000) >> 0x18;
	((uint8_t *)texture->data)[pos + 1] = (color & 0x00FF0000) >> 0x10;
	((uint8_t *)texture->data)[pos + 2] = (color & 0x0000FF00) >> 0x08;
	((uint8_t *)texture->data)[pos + 3] = (color & 0x000000FF) >> 0x00;
}

void setPixel(C3D_Tex* texture, int x, int y, u32 color) {
	const u32 pos = swizzle(x, y);
	writeColor(texture, pos, color);
}

bool setupGraphics() {
	gfxInitDefault();

	C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
	C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
	C2D_Prepare();

	#ifdef termtop
	consoleInit(GFX_TOP,NULL);
	#else
	top = C2D_CreateScreenTarget(GFX_TOP, GFX_RIGHT);
	#endif

	#ifdef term
	consoleInit(GFX_BOTTOM,NULL);
	#else
	bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_RIGHT);
	#endif
	

	texture_1 = new C3D_Tex;
	bool texSuccess = C3D_TexInit(texture_1, texwidth, texheight, GPU_RGBA8);
	if (!texSuccess) {
		std::cout << "Failed to initialize texture!" << std::endl;
		return false;
	}
	texture_2 = new C3D_Tex;
	texSuccess = C3D_TexInit(texture_2, texwidth, texheight, GPU_RGBA8);
	if (!texSuccess) {
		std::cout << "Failed to initialize texture!" << std::endl;
		return false;
	}
	#ifndef termtop
	upper_cell_img.tex = texture_1;
	upper_cell_img.subtex = new Tex3DS_SubTexture({(u16)texwidth, (u16)texheight, 0.0f, 1.0f, 1.0f, 0.0f});
	#endif
	#ifndef term
	lower_cell_img.tex = texture_1;
	lower_cell_img.subtex = new Tex3DS_SubTexture({(u16)texwidth, (u16)texheight, 0.0f, 1.0f, 1.0f, 0.0f});
	#endif

	for (int x = 0; x < texwidth; x++) {
		for (int y = 0; y < texheight; y++) {
			const u32 pos = swizzle(x, y);
			if (x-160 == y || x-80 == y || x == y || y == TS_HEIGHT/2 || x == TS_WIDTH/2) {
				writeColor(texture_1, pos, cell_color);
			} else {
				writeColor(texture_1, pos, dead_color);
			}
			writeColor(texture_2, pos, dead_color);
		}
	}
	return true;
}

void cleanupGraphics() {
	C2D_Fini();
	C3D_Fini();
	gfxExit();
}

void outlineRect(float x, float y, float w, float h, float thickness, u32 color) {
	C2D_DrawLine(x, y, color, x, y+h, color, thickness, 0);
	C2D_DrawLine(x, y, color, x+w, y, color, thickness, 0);
	C2D_DrawLine(x+w, y+h, color, x, y+h, color, thickness, 0);
	C2D_DrawLine(x+w, y+h, color, x+w, y, color, thickness, 0);
}

void swap() {
	#ifndef termtop
	upper_cell_img.tex = tex_2_front ? texture_1 : texture_2;
	#endif
	#ifndef term
	lower_cell_img.tex = tex_2_front ? texture_1 : texture_2;
	#endif
	tex_2_front = !tex_2_front;
}

void drawLine(touchPosition a, touchPosition b, bool alive) {
	C3D_Tex* tex = curtex();
	u32 color = alive ? cell_color : dead_color;
	if (a.px == 0 || b.px == 0) {
		int x = floor(((a.px + b.px) - BS_WIDTH / 2) / scale - pan_x);
		int y = floor(((a.py + b.py) - BS_HEIGHT / 2) / scale - pan_y);
		setPixel(tex, x, y, color);
		return;
	}
	int x0 = floor((a.px - BS_WIDTH / 2) / scale - pan_x);
	int y0 = floor((a.py - BS_HEIGHT / 2) / scale - pan_y);
	int x1 = floor((b.px - BS_WIDTH / 2) / scale - pan_x);
	int y1 = floor((b.py - BS_HEIGHT / 2) / scale - pan_y);
	// https://rosettacode.org/wiki/Bitmap/Bresenham%27s_line_algorithm#C
	int dx = abs(x1-x0), sx = x0<x1 ? 1 : -1;
	int dy = abs(y1-y0), sy = y0<y1 ? 1 : -1; 
	int err = (dx>dy ? dx : -dy)/2, e2;
  
	for(;;){
	  setPixel(tex, x0,y0, color);
	  if (x0==x1 && y0==y1) break;
	  e2 = err;
	  if (e2 >-dx) { err -= dy; x0 += sx; }
	  if (e2 < dy) { err += dx; y0 += sy; }
	}
}

bool cellInBounds(int x, int y) {
	return x >= 0 && y >= 0 && x < TS_WIDTH && y < TS_HEIGHT;
}

bool getCell(C3D_Tex* tex, int x, int y) {
	if (!cellInBounds(x, y))
		return false;
	u32 pos = swizzle(x, y);
	return ((uint8_t *)tex->data)[pos] == 0xff;
}

int getNeighbors(int x, int y) {
	return getCell(curtex(), x-1, y-1) + getCell(curtex(), x, y-1) + getCell(curtex(), x+1, y-1)
	 + getCell(curtex(), x-1, y) + getCell(curtex(), x+1, y)
	  + getCell(curtex(), x-1, y+1) + getCell(curtex(), x, y+1) + getCell(curtex(), x+1, y+1);
}

void copyA(C3D_Tex* texa, C3D_Tex* texb, int x, int y) {
	u32 pos = swizzle(x, y);
	((uint8_t *)texb->data)[pos] = ((uint8_t *)texa->data)[pos];
}

void simulate() {
	for (int x = 0; x < TS_WIDTH; x++) {
		for (int y = 0; y < TS_HEIGHT; y++) {
			int neighbors = getNeighbors(x, y);
			if (neighbors == 3) {
				setPixel(nexttex(), x, y, cell_color);
			} else if (neighbors != 2) {
				setPixel(nexttex(), x, y, dead_color);
			} else {
				copyA(curtex(), nexttex(), x, y);
			}
		}
	}
	swap();
}

void drawUI() {
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	#ifndef termtop
	C2D_TargetClear(top, clear_color);
	C2D_SceneBegin(top);
	C2D_DrawImageAt(upper_cell_img, 0, 0, 0);
	if (!playing)
		outlineRect(-pan_x-BS_WIDTH/scale/2, -pan_y-BS_HEIGHT/scale/2, BS_WIDTH/scale, BS_HEIGHT/scale, 1.2f, cursorMode ^ cursorSwap ? hi_ui_color : lo_ui_color);
	#endif

	#ifndef term
	if (!playing) {
		C2D_TargetClear(bottom, clear_color);
		C2D_SceneBegin(bottom);
		C2D_DrawImageAt(lower_cell_img, pan_x*scale+BS_WIDTH/2, pan_y*scale+BS_HEIGHT/2, 0, nullptr, scale, scale);
		if (touch.px + touch.py != 0) {
			outlineRect(touch.px-5, touch.py-5, 10, 10, 1.2f, cursorMode ^ cursorSwap ? hi_ui_color : lo_ui_color);
		}
	}
	if (queueWipe) {
		std::cout << playing << ":" << queueWipe << std::endl;
		C2D_TargetClear(bottom, clear_color);
		C2D_SceneBegin(bottom);
		queueWipe = false;
	}
	#endif
	C3D_FrameEnd(0);
}

void pan(float x, float y) {
	pan_x -= x;//* 128/scale;
	if (pan_x > -BS_WIDTH/scale/2)
		pan_x = -BS_WIDTH/scale/2;
	if (pan_x-BS_WIDTH/scale/2 < -TS_WIDTH) {
		pan_x = -TS_WIDTH+BS_WIDTH/scale/2;
	}
	pan_y += y;//* 128/scale;
	if (pan_y > -BS_HEIGHT/scale/2)
		pan_y = -BS_HEIGHT/scale/2;
	if (pan_y-BS_HEIGHT/scale/2 < -TS_HEIGHT) {
		pan_y = -TS_HEIGHT+BS_HEIGHT/scale/2;
	}
}

s16 normalize(int p) {
	float deadzone = 20;
	if (-deadzone < p && p < deadzone) {
		p = 0;
	} else if (p > 150) {
		p = 150;
	} else if (p < -150) {
		p = -150;
	}
	return p;
}

void normalize(circlePosition* pos) {
	pos->dx = normalize(pos->dx);
	pos->dy = normalize(pos->dy);
}

int main() {
	if (!setupGraphics()) {
		holdForExit();
		return -1;
	}
	std::cout << "Setup complete" << std::endl;
	
	// Main loop
	while (aptMainLoop()){
		hidScanInput();
		u32 kDown = hidKeysDown();
		if (kDown & KEY_START || kDown & KEY_X)
			break; // break in order to return to hbmenu
		
		if (kDown & KEY_A) {
			playing = !playing;
			queueWipe = playing;
		}
		if (kDown & KEY_B) {
			simulate();
			playing = false;
		}
		if (kDown & KEY_Y) {
			cursorMode = !cursorMode;
		}

		if (playing) {
			simulate();
		} else {
			if (kDown & KEY_R) {
				if (scale < 64) {
					scale = scale * 2;
				}
			}
			if (kDown & KEY_L) {
				if (scale > 1) {
					scale = scale / 2;
				}
			}
			if (kDown & KEY_DRIGHT) {
				pan(dpad_magnitude, 0);
				pan_x_delay = repeat_delay;
			}
			if (kDown & KEY_DLEFT) {
				pan(-dpad_magnitude, 0);
				pan_x_delay = repeat_delay;
			}
			if (kDown & KEY_DUP) {
				pan(0, dpad_magnitude);
				pan_y_delay = repeat_delay;
			}
			if (kDown & KEY_DDOWN) {
				pan(0, -dpad_magnitude);
				pan_y_delay = repeat_delay;
			}
			u32 kheld = hidKeysHeld();
			if (kheld & KEY_DRIGHT) {
				if (pan_x_delay > 0) {
					pan_x_delay--;
				} else {
					pan(dpad_magnitude, 0);
				}
			}
			if (kheld & KEY_DLEFT) {
				if (pan_x_delay > 0) {
					pan_x_delay--;
				} else {
					pan(-dpad_magnitude, 0);
				}
			}
			if (kheld & KEY_DUP) {
				if (pan_y_delay > 0) {
					pan_y_delay--;
				} else {
					pan(0, dpad_magnitude);
				}
			}
			if (kheld & KEY_DDOWN) {
				if (pan_y_delay > 0) {
					pan_y_delay--;
				} else {
					pan(0, -dpad_magnitude);
				}
			}
			cursorSwap = kheld & KEY_SELECT;

			circlePosition pos;
			hidCircleRead(&pos);
			normalize(&pos);
			float dx = pos.dx/150.0f;
			float dy = pos.dy/150.0f;
			pan(dx, dy);

	
			//Read the touch screen coordinates
			prevtouch = touch;
			hidTouchRead(&touch);
			if (touch.px != 0)
				drawLine(prevtouch, touch, cursorMode ^ cursorSwap);
		}

		drawUI();
	}


	cleanupGraphics();
	return 0;
}

