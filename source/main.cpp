#include <iostream>
#include <3ds.h>
#include <citro2d.h>
#include <format>
#include <fstream>
#include <sys/stat.h>

#define TS_WIDTH  400
#define TS_HEIGHT 240

#define BS_WIDTH  320
#define BS_HEIGHT 240

#define texwidth 512
#define texheight 256

// const u32 fps_color = C2D_Color32(0xff, 0xff, 0xff, 0xFF);
// const u32 hi_ui_color = C2D_Color32(0x10, 0xB0, 0xD0, 0xFF);
// const u32 lo_ui_color = C2D_Color32(0x40, 0x60, 0x70, 0xFF);
#define hi_ui_color 0xFFD0B010
#define lo_ui_color 0xFF706040

bool cursorMode = true; // true for drawing, false for erasing
bool cursorSwap = false; // if true, swap cursor mode

C3D_RenderTarget* top;
C2D_Image upper_cell_img;

C3D_RenderTarget* bottom;
C2D_Image lower_cell_img;

bool tex_2_front = false;

C3D_Tex* texture;

float scale = 16.0f;
float pan_x = 0;
float pan_y = 0;

const int repeat_delay = 8;

int pan_x_delay;
int pan_y_delay;

float dpad_magnitude = 0.2f;

touchPosition prevtouch;
touchPosition touch;

bool playing = false;
bool menu = false;

float fps = 0.0f;
C2D_Text fpstext;
C2D_TextBuf fpsbuf = C2D_TextBufNew(20);

C2D_ImageTint imagetint;

u32 swizzlestore[TS_WIDTH * TS_HEIGHT];
#define SIMSIZE TS_WIDTH * TS_HEIGHT
bool simulation_1[SIMSIZE];
bool simulation_2[SIMSIZE];

// menu
#define bg_menu_color 0xc0160505
#define fg_menu_color 0xFFd8cdcd
C2D_Text chk_label_text;
C2D_TextBuf chk_label_buf = C2D_TextBufNew(20);

// OPTIONS
#define dark_fps 0xFFFFFFFF
#define dark_clear  C2D_Color32(0x18, 0x18, 0x18, 0xFF)
#define dark_cell   C2D_Color32(0xFF, 0xFF, 0xFF, 0xFF)
#define light_fps 0xFF000000
#define light_clear C2D_Color32(0xFF, 0xFF, 0xFF, 0xFF)
#define light_cell  C2D_Color32(0x18, 0x18, 0x18, 0xFF)
u32 fps_color = dark_fps;
u32 clear_color = dark_clear;
u32 cell_color  = dark_cell;
bool showFPS    = false;
bool darkMode   = true;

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

int saveFile(std::string fileContents, std::string fileName) {
	struct stat st = {0};
	if (stat("/3ds/GoL/", &st) == -1) {
		mkdir("/3ds/GoL/", 0777);
	}
	std::string filePath = "/3ds/GoL/";
	filePath.append(fileName);
	std::cout << "Writing: " << filePath << std::endl;
	std::ofstream myfile;
	myfile.open(filePath, std::fstream::out | std::fstream::trunc);
	if (!myfile.is_open()) {
		return -1;
	}
	myfile << fileContents << std::endl;
	myfile.close();
	return 0;
}

int loadFile(std::string &fileContents, std::string fileName) {
	struct stat st = {0};

	if (stat("/3ds/GoL/", &st) == -1) {
		mkdir("/3ds/GoL/", 0777);
	}
	std::string filePath = "/3ds/GoL/";
	filePath.append(fileName);
	FILE* file = fopen(filePath.c_str(), "r");
	if (file == NULL) {
		return -1;
	}
	int length = 0;
	while (!feof(file)) {
		fileContents.append(1, fgetc(file));
		length++;
	}
	length--;
	fileContents = fileContents.substr(0,length);
	return 0;
}

bool storeSettings() {
	std::string settings = "00";
	settings[0] = showFPS ? '1' : '0';
	settings[1] = darkMode ? '1' : '0';
	int errcode = saveFile(settings, "settings");
	if (errcode != 0) {
		std::cout << "Failed to write file" << std::endl;
		return false;
	}
	return true;
}

bool loadSettings() {
	struct stat st = {0};
	if (stat("/3ds/GoL/", &st) == -1) {
		mkdir("/3ds/GoL/", 0777);
	}
	st = {0};
	if (stat("/3ds/GoL/settings", &st) == -1) 
		return storeSettings();

	std::string settings;
	int errcode = loadFile(settings, "settings");
	if (errcode != 0) {
		std::cout << "Failed to read file" << std::endl;
		return false;
	}
	if (settings.length() < 2) {
		std::cout << "Settings file improperly formatted" << std::endl;
		return false;
	}
	showFPS  = settings[0] != '0';
	darkMode = settings[1] != '0';
	return true;
}

void exportScreenshot() {

}

bool cellInBounds(int x, int y) {
	return x >= 0 && y >= 0 && x < TS_WIDTH && y < TS_HEIGHT;
}

u32 real_swizzle(int x, int y) {
	const u32 pos = ((((y >> 3) * (512 >> 3) + (x >> 3)) << 6) +
						((x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) |
						((x & 4) << 2) | ((y & 4) << 3)));
	return pos;
}

void preload_swizzle() {
	for (int x = 0; x < TS_WIDTH; x++) {
		for (int y = 0; y < TS_HEIGHT; y++) {
			swizzlestore[x + y * TS_WIDTH] = real_swizzle(x, y);
		}
	}
}

u32 swizzle(int x, int y) {
	return cellInBounds(x, y) ? swizzlestore[x + y * TS_WIDTH] : 0;
}

void setPixel(int pos, bool alive) {
	uint8_t oldvalue = ((uint8_t *)texture->data)[pos/2];
	uint8_t newvalue = (alive*0b1111) << (4*(pos%2));
	((uint8_t *)texture->data)[pos/2] = newvalue | (oldvalue & (0b1111 << (4*(1-(pos%2)))));
}

void setPixel(int x, int y, bool alive) {
	const u32 pos = swizzle(x, y);
	setPixel(pos, alive);
}

bool getCell(bool sim[], int x, int y) {
	if (!cellInBounds(x, y))
		return false;
	return sim[x + y * TS_WIDTH];
}

void simulate() {
	int neighbors;
	bool *next = tex_2_front ? simulation_1 : simulation_2;
	bool *cur = tex_2_front ? simulation_2 : simulation_1;
	for (int x = 0; x < TS_WIDTH; x++) {
		for (int y = 0; y < TS_HEIGHT; y++) {
			neighbors = 0;
			for (int dx = -1; dx <= 1; dx++) {
				for (int dy = -1; dy <= 1; dy++) {
					if (dx == 0 && dy == 0) continue;
					if (getCell(cur, x+dx, y+dy)) neighbors++;
				}
			}
			if (neighbors == 3) {
				next[x + y * TS_WIDTH] = true;
			} else if (neighbors != 2) {
				next[x + y * TS_WIDTH] = false;
			} else {
				next[x + y * TS_WIDTH] = getCell(cur, x, y);
			}
		}
	}
	memset(((uint8_t *)texture->data), 0, (texheight * texwidth) / 2);
	for (int pos = 0; pos < SIMSIZE; pos++) {
		if (next[pos])
			setPixel(swizzlestore[pos], next[pos]);
	}
	tex_2_front = !tex_2_front;
}

bool setupGraphics() {
	gfxInitDefault();

	C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
	C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
	C2D_Prepare();

	top = C2D_CreateScreenTarget(GFX_TOP, GFX_RIGHT);
	bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_RIGHT);	

	texture = new C3D_Tex;
	bool texSuccess = C3D_TexInit(texture, texwidth, texheight, GPU_A4);
	if (!texSuccess) {
		std::cout << "Failed to initialize texture!" << std::endl;
		return false;
	}
	upper_cell_img.tex = texture;
	upper_cell_img.subtex = new Tex3DS_SubTexture({(u16)texwidth, (u16)texheight, 0.0f, 1.0f, 1.0f, 0.0f});

	lower_cell_img.tex = texture;
	lower_cell_img.subtex = new Tex3DS_SubTexture({(u16)texwidth, (u16)texheight, 0.0f, 1.0f, 1.0f, 0.0f});

	clear_color = darkMode ? dark_clear:light_clear;
	cell_color  = darkMode ? dark_cell:light_cell;
	fps_color  = darkMode ? dark_fps:light_fps;
	C2D_PlainImageTint(&imagetint, cell_color, 1);

	preload_swizzle();

	for (int x = 0; x < TS_WIDTH; x++) {
		for (int y = 0; y < TS_HEIGHT; y++) {
			const u32 pos = x + y * TS_WIDTH;
			simulation_1[pos] = false;
			simulation_2[pos] = false;
			setPixel(x, y, false);
		}
	}
	return true;
}

void cleanupGraphics() {
	C2D_TextBufDelete(fpsbuf);
	C2D_Fini();
	C3D_Fini();
	gfxExit();
}

void outlineRect(float x, float y, float w, float h, float thickness, u32 color) {
	C2D_DrawLine(x, y, color, x, y+h, color, thickness, 1);
	C2D_DrawLine(x, y, color, x+w, y, color, thickness, 1);
	C2D_DrawLine(x+w, y+h, color, x, y+h, color, thickness, 1);
	C2D_DrawLine(x+w, y+h, color, x+w, y, color, thickness, 1);
}

void drawLine(touchPosition a, touchPosition b, bool alive) {
	bool* sim = tex_2_front ? simulation_2 : simulation_1;
	if (a.px == 0 || b.px == 0) {
		int x = floor(((a.px + b.px) - BS_WIDTH / 2) / scale - pan_x);
		int y = floor(((a.py + b.py) - BS_HEIGHT / 2) / scale - pan_y);
		sim[x + y * TS_WIDTH] = alive;
		setPixel(x, y, alive);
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
	  sim[x0 + y0 * TS_WIDTH] = alive;
	  setPixel(x0, y0, alive);
	  if (x0==x1 && y0==y1) break;
	  e2 = err;
	  if (e2 >-dx) { err -= dy; x0 += sx; }
	  if (e2 < dy) { err += dx; y0 += sy; }
	}
}

#define checkSize 16
#define uipad 6

bool drawCheckbox(int x, int y, bool checked, const char* label) {
	if (checked) {
		C2D_DrawRectSolid(x, y, 1, checkSize, checkSize, fg_menu_color);
	} else {
		outlineRect(x, y, checkSize, checkSize, 1, fg_menu_color);
	}
	C2D_TextBufClear(chk_label_buf);
	C2D_TextParse(&chk_label_text, chk_label_buf, label);
	C2D_TextOptimize(&chk_label_text);
	C2D_DrawText(&chk_label_text, C2D_WithColor, x+checkSize+uipad, y-1, 1, 0.6f, 0.6f, fg_menu_color);
	return prevtouch.px == 0 && (x < touch.px && touch.px < x+checkSize) && (y < touch.py && touch.py < y+checkSize);
}

bool drawButton(int x, int y, const char* label) {
	C2D_TextBufClear(chk_label_buf);
	C2D_TextParse(&chk_label_text, chk_label_buf, label);
	C2D_TextOptimize(&chk_label_text);

	float t_width, t_height;
	C2D_TextGetDimensions(&chk_label_text, 0.6f, 0.6f, &t_width, &t_height);

	bool active = (x < touch.px && touch.px < x+t_width+uipad*2) && (y < touch.py && touch.py < y+checkSize);

	if (active) {
		C2D_DrawRectSolid(x, y, 1, t_width+uipad*2+1, checkSize+1, fg_menu_color);
		C2D_DrawText(&chk_label_text, C2D_WithColor, x+uipad, y-1, 1, 0.6f, 0.6f, bg_menu_color);
	} else {
		C2D_DrawText(&chk_label_text, C2D_WithColor, x+uipad, y-1, 1, 0.6f, 0.6f, fg_menu_color);
		outlineRect(x, y, t_width+uipad*2, checkSize, 1, fg_menu_color);
	}
	return prevtouch.px == 0 && active;
}

void drawUI() {
	C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
	C2D_TargetClear(top, clear_color);
	C2D_SceneBegin(top);
	C2D_DrawImageAt(upper_cell_img, 0, 0, 0, &imagetint);

	if (!playing && !menu)
		outlineRect(-pan_x-BS_WIDTH/scale/2, -pan_y-BS_HEIGHT/scale/2, BS_WIDTH/scale, BS_HEIGHT/scale, 1.2f, cursorMode ^ cursorSwap ? hi_ui_color : lo_ui_color);

	if (showFPS) {
		char fpsString[32];
		snprintf(fpsString, sizeof(fpsString), "fps %.1f", fps); 
		
		C2D_TextBufClear(fpsbuf);
		C2D_TextParse(&fpstext, fpsbuf, fpsString);
		C2D_TextOptimize(&fpstext);
		C2D_DrawText(&fpstext, C2D_WithColor, 2, 2, 0, 0.3f, 0.3f, fps_color);
	}

	C2D_TargetClear(bottom, clear_color);
	C2D_SceneBegin(bottom);
	C2D_DrawImageAt(lower_cell_img, pan_x*scale+BS_WIDTH/2, pan_y*scale+BS_HEIGHT/2, 0, &imagetint, scale, scale);
	if (touch.px + touch.py != 0 && !menu) {
		outlineRect(touch.px-5, touch.py-5, 10, 10, 1.2f, cursorMode ^ cursorSwap ? hi_ui_color : lo_ui_color);
	}

	if (menu) {
		C2D_DrawRectSolid(10, 10, 0, BS_WIDTH-20, BS_HEIGHT-20, bg_menu_color);
		if (drawCheckbox(20, 20, showFPS, "FPS Debug")) {
			showFPS = !showFPS;
			storeSettings();
		}
		if (drawCheckbox(20, 20 + checkSize + uipad, darkMode, "Dark Mode")) {
			darkMode = !darkMode;
			clear_color = darkMode ? dark_clear:light_clear;
			cell_color  = darkMode ? dark_cell:light_cell;
			fps_color  = darkMode ? dark_fps:light_fps;
			C2D_PlainImageTint(&imagetint, cell_color, 1);
			storeSettings();
		}
		if (drawButton(20, 20 + (checkSize+uipad)*2, "Export Screenshot"))
			exportScreenshot();
	}
	C3D_FrameEnd(0);
}

void pan(float x, float y) {
	pan_x -= x * 2;
	if (pan_x > -BS_WIDTH/scale/2)
		pan_x = -BS_WIDTH/scale/2;
	if (pan_x-BS_WIDTH/scale/2 < -TS_WIDTH) {
		pan_x = -TS_WIDTH+BS_WIDTH/scale/2;
	}
	pan_y += y * 2;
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

void updateFPS() {
    static u64 lastFrameTime = 0;
    u64 currentTime = osGetTime(); // milliseconds

    if (lastFrameTime == 0) {
        lastFrameTime = currentTime;
        return;
    }

    u64 deltaTime = currentTime - lastFrameTime;

    if (deltaTime == 0) deltaTime = 1; // avoid div by zero

    fps = 1000.0f / deltaTime; // 1000 ms per second

    lastFrameTime = currentTime;
}

int main() {
	if (!loadSettings()) {
		holdForExit();
		return -1;
	}
	if (!setupGraphics()) {
		holdForExit();
		return -1;
	}
	std::cout << "Setup complete" << std::endl;
	
	// Main loop
	while (aptMainLoop()){
		hidScanInput();
		u32 kDown = hidKeysDown();
		// if ((kDown & KEY_START) && (kDown & KEY_SELECT))
		if (kDown & KEY_START)
			break; // break in order to return to hbmenu
		
		if (kDown & KEY_X) {
			menu = !menu;
		}
		if (!menu) {
			if (kDown & KEY_A) {
				playing = !playing;
			}
			if (kDown & KEY_B) {
				simulate();
				playing = false;
			}
		}
		if (menu) {
			prevtouch = touch;
			hidTouchRead(&touch);
		} else if (playing) {
			simulate();
		} else {
			if (kDown & KEY_Y) {
				cursorMode = !cursorMode;
			}
			if ((kDown & KEY_R) && scale < 64)
					scale = scale * 2;
			if ((kDown & KEY_L) && scale > 1)
					scale = scale / 2;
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
			if (touch.px != 0) {
				drawLine(prevtouch, touch, cursorMode ^ cursorSwap);
			}
		}
		if (showFPS)
			updateFPS();
		drawUI();
	}


	cleanupGraphics();
	return 0;
}

