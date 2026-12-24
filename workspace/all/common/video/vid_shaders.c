/////////////////////////////////////////////////////////////////////////////////////////
// File: common/video/vid_shaders.c
// GLSL shader compilation/caching, multi-pass shader pipeline, effect/overlay prep,
// achievement notification overlay, and PLAT_GL_Swap.
/////////////////////////////////////////////////////////////////////////////////////////

#include "vid_internal.h"
#include "shader_strip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

int vid_final_scale_filter = GL_LINEAR;
int vid_reload_shader_textures = 1;
int vid_shader_reset_requested = 0;
pthread_mutex_t video_prep_mutex = PTHREAD_MUTEX_INITIALIZER;
NotificationOverlay vid_notif = {0};

static char* overlay_path = NULL;
static int overlayUpdated = 0;

void VID_freeOverlayPath(void) {
	pthread_mutex_lock(&video_prep_mutex);
	free(overlay_path);
	overlay_path = NULL;
	pthread_mutex_unlock(&video_prep_mutex);
}

// shader stuff

typedef struct Shader {
	int srcw;
	int srch;
	int texw;
	int texh;
	int filter;
	GLuint shader_p;
	int scale;
	int srctype;
	int scaletype;
	GLuint texture;
	int updated;
	GLint u_FrameDirection;
	GLint u_FrameCount;
	GLint u_OutputSize;
	GLint u_TextureSize;
	GLint u_InputSize;
	GLint OrigInputSize;
	GLint u_OrigTextureSize;
	GLint u_OrigTexture;
	GLint texLocation;
	GLint texelSizeLocation;
	ShaderParam* pragmas; // Dynamic array of parsed pragma parameters
	int num_pragmas;	  // Count of valid pragma parameters

} Shader;

// Location 0 is the Texture sampler in the system shaders, so a pass with no
// shader-specific uniforms must mark every location unresolved, not zero.
#define SHADER_NO_UNIFORMS                                           \
	.u_FrameDirection = -1, .u_FrameCount = -1, .u_OutputSize = -1,  \
	.u_TextureSize = -1, .u_InputSize = -1, .OrigInputSize = -1,     \
	.u_OrigTextureSize = -1, .u_OrigTexture = -1, .texLocation = -1, \
	.texelSizeLocation = -1

GLuint g_shader_default = 0;
GLuint g_shader_overlay = 0;
GLuint g_noshader = 0;

Shader* shaders[MAXSHADERS] = {
	&(Shader){.shader_p = 0, .scale = 1, .filter = GL_LINEAR, .scaletype = 1, .srctype = 0, .texture = 0, .updated = 1, SHADER_NO_UNIFORMS},
	&(Shader){.shader_p = 0, .scale = 1, .filter = GL_LINEAR, .scaletype = 1, .srctype = 0, .texture = 0, .updated = 1, SHADER_NO_UNIFORMS},
	&(Shader){.shader_p = 0, .scale = 1, .filter = GL_LINEAR, .scaletype = 1, .srctype = 0, .texture = 0, .updated = 1, SHADER_NO_UNIFORMS},
};

static int nrofshaders = 0; // choose between 1 and 3 pipelines, > pipelines = more cpu usage, but more shader options and shader upscaling stuff

// The untouched pass-0 input frame, exposed to shaders as OrigTexture (unit 1)
// / OrigTextureSize. Shaders written for current NextUI
// declare these; an unset sampler falls back to unit 0 but an unset
// OrigTextureSize reads as vec2(0) and any coordinate math dividing by it goes
// NaN — undefined per-frame sampling that shows up as screen flicker
// (e.g. PT_SkyWalker541). Our source texture is allocated at exactly the frame
// size, so OrigTextureSize == the frame dimensions.
static GLuint orig_texture_gl = 0;
static int orig_frame_w = 0, orig_frame_h = 0;

// Attribute and matrix locations of the programs runShaderPass draws with, looked up once per program. Emptied by
// everything that creates a program: GL hands out a deleted program's id again.
typedef struct {
	GLuint program;
	GLint vertex_coord, tex_coord, mvp;
} ProgramLocations;
static ProgramLocations program_locations[MAXSHADERS + 4]; // + default, overlay, noshader, hwr.present_program
static int program_locations_count = 0;

static ProgramLocations programLocations(GLuint program) {
	for (int i = 0; i < program_locations_count; i++)
		if (program_locations[i].program == program)
			return program_locations[i];
	ProgramLocations l = {
		program,
		glGetAttribLocation(program, "VertexCoord"),
		glGetAttribLocation(program, "TexCoord"),
		glGetUniformLocation(program, "MVPMatrix"),
	};
	if (program_locations_count < MAXSHADERS + 4)
		program_locations[program_locations_count++] = l;
	return l;
}

void VID_invalidateProgramLocations(void) {
	program_locations_count = 0;
}

void PLAT_setNotificationSurface(SDL_Surface* surface, int x, int y) {
	vid_notif.surface = surface;
	vid_notif.x = x;
	vid_notif.y = y;
	vid_notif.dirty = 1;
}

SDL_Surface* PLAT_getNotificationSurface(int* x, int* y) {
	if (x)
		*x = vid_notif.x;
	if (y)
		*y = vid_notif.y;
	return vid_notif.surface;
}

void PLAT_clearNotificationSurface(void) {
	vid_notif.surface = NULL;
	vid_notif.dirty = 0;
}


#define MAX_SHADERLINE_LENGTH 512
int extractPragmaParameters(const char* shaderSource, ShaderParam* params, int maxParams) {
	char line[MAX_SHADERLINE_LENGTH];
	int paramCount = 0;

	const char* currentPos = shaderSource;

	while (*currentPos && paramCount < maxParams) {
		ShaderStrip_readLine(&currentPos, line, sizeof(line));

		ShaderParam* p = &params[paramCount];
		float vals[4];
		int parsed = ShaderStrip_parsePragma(line, p->name, p->label, vals);
		if (parsed > 0) {
			p->def = vals[0];
			p->min = vals[1];
			p->max = vals[2];
			p->step = vals[3];
			paramCount++;
		} else if (parsed < 0) {
			fprintf(stderr, "Failed to parse line:\n%s\n", line);
		}
	}

	return paramCount; // number of parameters found
}

static uint32_t fnv1a(uint32_t h, const char* s) {
	for (; s && *s; s++)
		h = (h ^ (uint8_t)*s) * 16777619u;
	return h;
}

// Binaries are only valid for the exact source and driver that built them, so
// both go into the cache file name: an edited shader or a driver update misses
// the cache instead of loading a stale binary.
static uint32_t shader_cache_hash(const char* vertex_source, const char* fragment_source) {
	uint32_t h = 2166136261u;
	h = fnv1a(h, (const char*)glGetString(GL_RENDERER));
	h = fnv1a(h, (const char*)glGetString(GL_VERSION));
	h = fnv1a(h, vertex_source);
	h = fnv1a(h, fragment_source);
	return h;
}

static GLuint compile_shader(GLenum type, const char* source) {
	if (!source)
		return 0;
	GLuint shader = glCreateShader(type);
	glShaderSource(shader, 1, &source, NULL);
	glCompileShader(shader);

	GLint compiled;
	glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
	if (!compiled) {
		char log[512];
		glGetShaderInfoLog(shader, sizeof(log), NULL, log);
		fprintf(stderr, "Shader compilation failed:\n%s\n", log);
		glDeleteShader(shader);
		return 0;
	}
	return shader;
}

// The program for these two sources (either may be NULL: unreadable), from the binary cache when it has them; 0 when
// it can't be built.
static GLuint link_program(const char* vertex_source, const char* fragment_source, const char* cache_key) {
	VID_invalidateProgramLocations();

	char cache_path[512];
	snprintf(cache_path, sizeof(cache_path), "%s/.shadercache/%s-%08x.bin", SDCARD_PATH, cache_key,
			 (unsigned)shader_cache_hash(vertex_source, fragment_source));

	GLuint program = glCreateProgram();
	GLint success;

	// Try to load cached binary first
	FILE* f = fopen(cache_path, "rb");
	if (f) {
		GLint binaryFormat = 0;
		long file_size = -1;
		size_t length = 0;
		void* binary = NULL;

		// A corrupt or truncated cache must never crash — validate every step
		// (format read, seekable size, allocation, full read) and fall back to
		// the normal compile path on any failure.
		if (fread(&binaryFormat, sizeof(GLint), 1, f) == 1 &&
			fseek(f, 0, SEEK_END) == 0 &&
			(file_size = ftell(f)) > (long)sizeof(GLint)) {
			length = (size_t)file_size - sizeof(GLint);
			if (fseek(f, sizeof(GLint), SEEK_SET) == 0) {
				binary = malloc(length);
				if (binary && fread(binary, 1, length, f) != length) {
					free(binary);
					binary = NULL;
				}
			}
		}
		fclose(f);

		if (binary) {
			glProgramBinary(program, binaryFormat, binary, length);
			free(binary);

			glGetProgramiv(program, GL_LINK_STATUS, &success);
			if (success) {
				LOG_info("Loaded shader program from cache: %s\n", cache_key);
				return program;
			} else {
				LOG_info("Cache load failed, falling back to compile.\n");
				glDeleteProgram(program);
				program = glCreateProgram();
			}
		}
	}

	// Compile and link if cache failed
	GLuint vertex_shader = compile_shader(GL_VERTEX_SHADER, vertex_source);
	GLuint fragment_shader = compile_shader(GL_FRAGMENT_SHADER, fragment_source);
	glAttachShader(program, vertex_shader);
	glAttachShader(program, fragment_shader);
	glProgramParameteri(program, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
	glLinkProgram(program);
	// flagged only: they go with the program they are attached to
	if (vertex_shader)
		glDeleteShader(vertex_shader);
	if (fragment_shader)
		glDeleteShader(fragment_shader);
	glGetProgramiv(program, GL_LINK_STATUS, &success);

	if (!success) {
		GLint logLength;
		glGetProgramiv(program, GL_INFO_LOG_LENGTH, &logLength);
		char* log = (char*)malloc(logLength);
		glGetProgramInfoLog(program, logLength, &logLength, log);
		LOG_error("Program link error: %s\n", log ? log : "");
		free(log);
		// 0 lets the draw path fall back to g_noshader instead of drawing
		// black with an unlinked program.
		glDeleteProgram(program);
		return 0;
	}

	GLint binaryLength;
	GLenum binaryFormat;
	glGetProgramiv(program, GL_PROGRAM_BINARY_LENGTH, &binaryLength);
	void* binary = malloc(binaryLength);
	glGetProgramBinary(program, binaryLength, NULL, &binaryFormat, binary);

	char shadercache_dir[MAX_PATH];
	snprintf(shadercache_dir, sizeof(shadercache_dir), "%s/.shadercache", SDCARD_PATH);
	mkdir(shadercache_dir, 0755);
	f = fopen(cache_path, "wb");
	if (f) {
		fwrite(&binaryFormat, sizeof(GLenum), 1, f);
		fwrite(binary, 1, binaryLength, f);
		fclose(f);
		LOG_info("Saved shader program to cache: %s\n", cache_key);
	}
	free(binary);

	LOG_info("Program linked and cached\n");
	return program;
}

static char* load_shader_source(const char* filename) {
	char filepath[256];
	snprintf(filepath, sizeof(filepath), "%s", filename);
	FILE* file = fopen(filepath, "rb");
	if (!file) {
		fprintf(stderr, "Failed to open shader file: %s\n", filepath);
		return NULL;
	}

	fseek(file, 0, SEEK_END);
	long length = ftell(file);
	rewind(file);
	if (length < 0) {
		fclose(file);
		return NULL;
	}

	char* source = (char*)malloc(length + 1);
	if (!source) {
		fprintf(stderr, "Memory allocation failed\n");
		fclose(file);
		return NULL;
	}

	size_t got = fread(source, 1, length, file);
	source[got] = '\0';
	fclose(file);
	return source;
}

// The text to compile for one stage of a .glsl file (malloc'd), NULL when it can't be built.
static char* build_stage_source(GLenum type, const char* source) {
	if (!source)
		return NULL;

	// Filter out lines starting with "#pragma parameter"
	char* cleaned = ShaderStrip_parameters(source);
	if (!cleaned) {
		fprintf(stderr, "Out of memory\n");
		return NULL;
	}

	const char* define = NULL;
	const char* default_precision = NULL;
	if (type == GL_VERTEX_SHADER) {
		define = "#define VERTEX\n";
	} else if (type == GL_FRAGMENT_SHADER) {
		define = "#define FRAGMENT\n";
		default_precision =
			"#ifdef GL_ES\n"
			// compat fix for fwidth, dFdx, dFdy
			"#ifdef GL_OES_standard_derivatives\n"
			"#extension GL_OES_standard_derivatives : enable\n"
			"#endif\n"
			"#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
			"precision highp float;\n"
			"#else\n"
			"precision mediump float;\n"
			"#endif\n"
			"#endif\n"
			"#define PARAMETER_UNIFORM\n";
	} else {
		fprintf(stderr, "Unsupported shader type\n");
		free(cleaned);
		return NULL;
	}

	const char* version_start = strstr(cleaned, "#version");
	const char* version_end = version_start ? strchr(version_start, '\n') : NULL;

	const char* replacement_version = "#version 300 es\n";
	const char* fallback_version = "#version 100\n";

	char* combined = NULL;
	size_t define_len = strlen(define);
	size_t precision_len = default_precision ? strlen(default_precision) : 0;
	size_t source_len = strlen(cleaned);
	size_t combined_len = 0;

	int should_replace_with_300es = 0;
	if (version_start && version_end) {
		char version_str[32] = {0};
		size_t len = version_end - version_start;
		if (len < sizeof(version_str)) {
			strncpy(version_str, version_start, len);
			version_str[len] = '\0';

			if (
				strstr(version_str, "#version 110") ||
				strstr(version_str, "#version 120") ||
				strstr(version_str, "#version 130") ||
				strstr(version_str, "#version 140") ||
				strstr(version_str, "#version 150") ||
				strstr(version_str, "#version 330") ||
				strstr(version_str, "#version 400") ||
				strstr(version_str, "#version 410") ||
				strstr(version_str, "#version 420") ||
				strstr(version_str, "#version 430") ||
				strstr(version_str, "#version 440") ||
				strstr(version_str, "#version 450")) {
				should_replace_with_300es = 1;
			}
		}
	}

	if (version_start && version_end && should_replace_with_300es) {
		size_t header_len = version_end - cleaned + 1;
		size_t version_len = strlen(replacement_version);
		combined_len = version_len + define_len + precision_len + (source_len - header_len) + 1;
		combined = (char*)malloc(combined_len);
		if (!combined) {
			fprintf(stderr, "Out of memory\n");
			free(cleaned);
			return NULL;
		}

		strcpy(combined, replacement_version);
		strcat(combined, define);
		if (default_precision)
			strcat(combined, default_precision);
		strcat(combined, cleaned + header_len);
	} else if (version_start && version_end) {
		size_t header_len = version_end - cleaned + 1;
		combined_len = header_len + define_len + precision_len + (source_len - header_len) + 1;
		combined = (char*)malloc(combined_len);
		if (!combined) {
			fprintf(stderr, "Out of memory\n");
			free(cleaned);
			return NULL;
		}

		memcpy(combined, cleaned, header_len);
		memcpy(combined + header_len, define, define_len);
		if (default_precision)
			memcpy(combined + header_len + define_len, default_precision, precision_len);
		strcpy(combined + header_len + define_len + precision_len, cleaned + header_len);
	} else {
		size_t version_len = strlen(fallback_version);
		combined_len = version_len + define_len + precision_len + source_len + 1;
		combined = (char*)malloc(combined_len);
		if (!combined) {
			fprintf(stderr, "Out of memory\n");
			free(cleaned);
			return NULL;
		}

		strcpy(combined, fallback_version);
		strcat(combined, define);
		if (default_precision)
			strcat(combined, default_precision);
		strcat(combined, cleaned);
	}

	free(cleaned);
	return combined;
}

// Builds a .glsl file's program from its text (NULL when unreadable: no program)
static GLuint load_program(const char* source, const char* cache_key) {
	char* vertex = build_stage_source(GL_VERTEX_SHADER, source);
	char* fragment = build_stage_source(GL_FRAGMENT_SHADER, source);
	GLuint program = link_program(vertex, fragment, cache_key);
	free(vertex);
	free(fragment);
	return program;
}

static GLuint load_system_program(const char* filename) {
	char filepath[MAX_PATH];
	snprintf(filepath, sizeof(filepath), "%s/shaders/%s", SYSTEM_PATH, filename);
	char* source = load_shader_source(filepath);
	GLuint program = load_program(source, filename);
	free(source);
	return program;
}

void PLAT_initShaders() {
	SDL_GL_MakeCurrent(vid.window, vid.gl_context);
	glViewport(0, 0, vid_device_width, vid_device_height);

	// Final display shader (simple texture blit)
	g_shader_default = load_system_program("default.glsl");

	// Overlay shader, for png overlays and static line/grid overlays
	g_shader_overlay = load_system_program("overlay.glsl");

	// Stand-in for a shader that failed to compile (shader_p == 0)
	g_noshader = load_system_program("noshader.glsl");

	LOG_info("default shaders loaded, %i\n\n", g_shader_default);
}

void PLAT_initNotificationTexture(void) {
	// Pre-allocate notification texture to avoid frame skip on first notification
	glGenTextures(1, &vid_notif.tex);
	glBindTexture(GL_TEXTURE_2D, vid_notif.tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	// Allocate full-screen texture with transparent pixels
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, vid_device_width, vid_device_height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	vid_notif.tex_w = vid_device_width;
	vid_notif.tex_h = vid_device_height;
}

void PLAT_resetShaders() {
	vid_reload_shader_textures = 1;
	vid_shader_reset_requested = 1;
}

#define MAX_SHADER_PRAGMAS 32
void loadShaderPragmas(Shader* shader, const char* shaderSource) {
	free(shader->pragmas);
	shader->num_pragmas = 0;
	shader->pragmas = calloc(MAX_SHADER_PRAGMAS, sizeof(ShaderParam));
	if (!shader->pragmas) {
		fprintf(stderr, "Out of memory allocating shader pragmas\n");
		return;
	}
	shader->num_pragmas = extractPragmaParameters(shaderSource, shader->pragmas, MAX_SHADER_PRAGMAS);
}

ShaderParam* PLAT_getShaderPragmas(int i) {
	return shaders[i]->pragmas;
}

void PLAT_updateShader(int i, const char* filename, int* scale, int* filter, int* scaletype, int* srctype) {
	if (i < 0 || i >= nrofshaders) {
		return;
	}
	Shader* shader = shaders[i];

	if (filename != NULL) {
		SDL_GL_MakeCurrent(vid.window, vid.gl_context);
		LOG_info("loading shader \n");

		char filepath[512];
		snprintf(filepath, sizeof(filepath), "%s/Shaders/glsl/%s", SDCARD_PATH, filename);
		// NULL when it can't be read; extractPragmaParameters needs a string
		char* shaderSource = load_shader_source(filepath);
		loadShaderPragmas(shader, shaderSource ? shaderSource : "");

		// Link the shader program
		if (shader->shader_p != 0) {
			LOG_info("Deleting previous shader %i\n", shader->shader_p);
			glDeleteProgram(shader->shader_p);
		}
		shader->shader_p = load_program(shaderSource, filename);
		free(shaderSource);

		shader->u_FrameDirection = glGetUniformLocation(shader->shader_p, "FrameDirection");
		shader->u_FrameCount = glGetUniformLocation(shader->shader_p, "FrameCount");
		shader->u_OutputSize = glGetUniformLocation(shader->shader_p, "OutputSize");
		shader->u_TextureSize = glGetUniformLocation(shader->shader_p, "TextureSize");
		shader->u_InputSize = glGetUniformLocation(shader->shader_p, "InputSize");
		shader->OrigInputSize = glGetUniformLocation(shader->shader_p, "OrigInputSize");
		shader->u_OrigTextureSize = glGetUniformLocation(shader->shader_p, "OrigTextureSize");
		shader->u_OrigTexture = glGetUniformLocation(shader->shader_p, "OrigTexture");
		shader->texLocation = glGetUniformLocation(shader->shader_p, "Texture");
		shader->texelSizeLocation = glGetUniformLocation(shader->shader_p, "texelSize");
		for (int i = 0; i < shader->num_pragmas; ++i) {
			shader->pragmas[i].uniformLocation = glGetUniformLocation(shader->shader_p, shader->pragmas[i].name);
			shader->pragmas[i].value = shader->pragmas[i].def;

			LOG_info("Param: %s = %f (min: %f, max: %f, step: %f)\n",
					 shader->pragmas[i].name,
					 shader->pragmas[i].def,
					 shader->pragmas[i].min,
					 shader->pragmas[i].max,
					 shader->pragmas[i].step);
		}

		if (shader->shader_p == 0) {
			LOG_info("Shader linking failed for %s\n", filename);
		} else {
			LOG_info("Shader Program Linking Success %s shader ID is %i\n", filename, shader->shader_p);
		}
	}
	if (scale != NULL) {
		shader->scale = *scale + 1;
		vid_reload_shader_textures = 1;
	}
	if (scaletype != NULL) {
		shader->scaletype = *scaletype;
	}
	if (srctype != NULL) {
		shader->srctype = *srctype;
	}
	if (filter != NULL) {
		shader->filter = (*filter == 1) ? GL_LINEAR : GL_NEAREST;
		vid_reload_shader_textures = 1;
	}
	shader->updated = 1;
}


void PLAT_setShaders(int nr) {
	LOG_info("set nr of shaders to %i\n", nr);
	nrofshaders = nr;
	vid_reload_shader_textures = 1;
}

void PLAT_setSharpness(int sharpness) {
	if (sharpness == 1) {
		vid_final_scale_filter = GL_LINEAR;
	} else {
		vid_final_scale_filter = GL_NEAREST;
	}
	vid_reload_shader_textures = 1;
}

static struct FX_Context {
	int scale;
	int type;
	int color;
	int next_scale;
	int next_type;
	int next_color;
} effect = {
	.scale = 1,
	.next_scale = 1,
	.type = EFFECT_NONE,
	.next_type = EFFECT_NONE,
	.color = 0,
	.next_color = 0,
};
static char* effect_path;
static char effect_path_buf[MAX_PATH];
static int effectUpdated = 0;

static void updateEffect(void) {
	pthread_mutex_lock(&video_prep_mutex);
	bool changed = effect.next_scale != effect.scale || effect.next_type != effect.type || effect.next_color != effect.color;
	effect.scale = effect.next_scale;
	effect.type = effect.next_type;
	effect.color = effect.next_color;
	int type = effect.type;
	int scale = effect.scale;
	pthread_mutex_unlock(&video_prep_mutex);

	if (!changed || type == EFFECT_NONE)
		return;

	// the pattern drawn for the nearest scale at or below this one (the smallest for less)
	static const int line_sizes[] = {2, 3, 4, 5, 6, 8};
	static const int grid_sizes[] = {2, 3, 4, 5, 6, 8, 11};
	const int* sizes = type == EFFECT_LINE ? line_sizes : grid_sizes;
	int count = type == EFFECT_LINE ? (int)(sizeof(line_sizes) / sizeof(line_sizes[0]))
									: (int)(sizeof(grid_sizes) / sizeof(grid_sizes[0]));
	int size = sizes[0];
	for (int i = 1; i < count && scale >= sizes[i]; i++)
		size = sizes[i];
	snprintf(effect_path_buf, sizeof(effect_path_buf), "%s/%s-%d.png", RES_PATH,
			 type == EFFECT_LINE ? "line" : "grid", size);
	effect_path = effect_path_buf;
	effectUpdated = 1;
}

void PLAT_setOverlay(const char* filename, const char* tag) {
	char* new_path = NULL;
	if (!filename || strcmp(filename, "") == 0 || strcmp(filename, "None") == 0) {
		new_path = strdup("");
		LOG_info("Skipping overlay update.\n");
	} else {
		char overlays_folder[MAX_PATH];
		snprintf(overlays_folder, sizeof(overlays_folder), "%s/Overlays", SDCARD_PATH);

		size_t path_len = strlen(overlays_folder) + strlen(tag) + strlen(filename) + 3; // two slashes and the NUL
		new_path = malloc(path_len);
		if (!new_path) {
			perror("malloc failed");
		} else {
			snprintf(new_path, path_len, "%s/%s/%s", overlays_folder, tag, filename);
			LOG_info("Overlay path set to: %s\n", new_path);
		}
	}

	// PrepareFrameThread copies overlay_path under this mutex before loading,
	// so the old string can only be freed once it is swapped out here.
	pthread_mutex_lock(&video_prep_mutex);
	char* old_path = overlay_path;
	overlay_path = new_path;
	overlayUpdated = 1;
	pthread_mutex_unlock(&video_prep_mutex);
	free(old_path);
}


void PLAT_setEffect(int next_type) {
	pthread_mutex_lock(&video_prep_mutex);
	effect.next_type = next_type;
	pthread_mutex_unlock(&video_prep_mutex);
}
void PLAT_setEffectColor(int next_color) {
	pthread_mutex_lock(&video_prep_mutex);
	effect.next_color = next_color;
	pthread_mutex_unlock(&video_prep_mutex);
}
void PLAT_setEffectScale(int scale) {
	pthread_mutex_lock(&video_prep_mutex);
	effect.next_scale = scale;
	pthread_mutex_unlock(&video_prep_mutex);
}

static int frame_count = 0;
static void runShaderPass(GLuint src_texture, GLuint shader_program, GLuint* target_texture,
						  int x, int y, int dst_width, int dst_height, Shader* shader, int alpha, int filter) {
	static GLuint static_VAO = 0, static_VBO = 0;
	static GLuint last_program = 0;
	static GLfloat texelSize[2] = {-1.0f, -1.0f};
	static GLuint fbo = 0;
	static GLuint last_bound_texture = 0;
	static GLint max_tex_size = 0;
	static int logged_bad_size = 0;
	GLenum pre_err;

	while ((pre_err = glGetError()) != GL_NO_ERROR) {
		(void)pre_err;
	}

	if (max_tex_size == 0) {
		glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_tex_size);
		if (max_tex_size <= 0) {
			max_tex_size = 2048;
		}
	}

	if (dst_width <= 0 || dst_height <= 0 || dst_width > max_tex_size || dst_height > max_tex_size) {
		if (!logged_bad_size) {
			LOG_error("Shader pass invalid target size: %dx%d (max %d)\n", dst_width, dst_height, max_tex_size);
			logged_bad_size = 1;
		}
		return;
	}

	if (vid_shader_reset_requested) {
		// Force rebuild of GL objects and cached state
		if (static_VAO) {
			glDeleteVertexArrays(1, &static_VAO);
			static_VAO = 0;
		}
		if (static_VBO) {
			glDeleteBuffers(1, &static_VBO);
			static_VBO = 0;
		}
		last_program = 0;
		if (fbo) {
			glDeleteFramebuffers(1, &fbo);
			fbo = 0;
		}
		last_bound_texture = 0;
	}

	if (vid_hwr.state_dirty) {
		// A GPU core ran on this context: the cached program/texture say
		// nothing about what is bound now, and the attribute setup below
		// records into whatever VAO/VBO is current -- rebind ours first.
		last_program = 0;
		last_bound_texture = 0;
		if (static_VAO) {
			glBindVertexArray(static_VAO);
			glBindBuffer(GL_ARRAY_BUFFER, static_VBO);
		}
		vid_hwr.state_dirty = 0;
	}

	texelSize[0] = 1.0f / shader->texw;
	texelSize[1] = 1.0f / shader->texh;


	if (shader_program != last_program)
		glUseProgram(shader_program);

	if (static_VAO == 0) {
		glGenVertexArrays(1, &static_VAO);
		glGenBuffers(1, &static_VBO);
		glBindVertexArray(static_VAO);
		glBindBuffer(GL_ARRAY_BUFFER, static_VBO);

		float vertices[] = {
			// x,    y,    z,    w,     u,    v,    s,    t
			-1.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f,  // top-left
			-1.0f, -1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, // bottom-left
			1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f,	  // top-right
			1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f	  // bottom-right
		};

		glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
	}

	if (shader_program != last_program) {
		const ProgramLocations loc = programLocations(shader_program);
		if (loc.vertex_coord >= 0) {
			glVertexAttribPointer(loc.vertex_coord, 4, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)0);
			glEnableVertexAttribArray(loc.vertex_coord);
		}
		if (loc.tex_coord >= 0) {
			glVertexAttribPointer(loc.tex_coord, 4, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)(4 * sizeof(float)));
			glEnableVertexAttribArray(loc.tex_coord);
		}

		if (shader->u_FrameDirection >= 0)
			glUniform1i(shader->u_FrameDirection, 1);
		if (shader->u_FrameCount >= 0)
			glUniform1i(shader->u_FrameCount, frame_count);
		if (shader->u_OutputSize >= 0)
			glUniform2f(shader->u_OutputSize, dst_width, dst_height);
		if (shader->u_TextureSize >= 0)
			glUniform2f(shader->u_TextureSize, shader->texw, shader->texh);
		if (shader->OrigInputSize >= 0)
			glUniform2f(shader->OrigInputSize, shader->srcw, shader->srch);
		if (shader->u_OrigTextureSize >= 0)
			glUniform2f(shader->u_OrigTextureSize, orig_frame_w, orig_frame_h);
		if (shader->u_InputSize >= 0)
			glUniform2f(shader->u_InputSize, shader->srcw, shader->srch);
		for (int i = 0; i < shader->num_pragmas; ++i) {
			glUniform1f(shader->pragmas[i].uniformLocation, shader->pragmas[i].value);
		}

		if (loc.mvp >= 0) {
			float identity[16] = {
				1, 0, 0, 0,
				0, 1, 0, 0,
				0, 0, 1, 0,
				0, 0, 0, 1};
			glUniformMatrix4fv(loc.mvp, 1, GL_FALSE, identity);
		}
		glBindVertexArray(static_VAO);
	}
	if (target_texture) {
		if (*target_texture != 0 && !glIsTexture(*target_texture)) {
			*target_texture = 0;
			shader->updated = 1;
		}
		const bool allocate = *target_texture == 0 || shader->updated || vid_reload_shader_textures;
		if (allocate) {
			if (*target_texture == 0)
				glGenTextures(1, target_texture);
			glActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D, *target_texture);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, dst_width, dst_height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
			shader->updated = 0;
		}
		if (fbo == 0) {
			glGenFramebuffers(1, &fbo);
		}

		// Always bind before attaching to avoid stale state after swaps
		glBindFramebuffer(GL_FRAMEBUFFER, fbo);

		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *target_texture, 0);

		GLenum err = glGetError();
		if (err != GL_NO_ERROR) {
			LOG_error("Framebuffer error: %d\n", err);
			LOG_info("Failed to bind framebuffer with texture %u\n", *target_texture);
		}

		// only a new allocation can change the answer
		GLenum status = allocate ? glCheckFramebufferStatus(GL_FRAMEBUFFER) : GL_FRAMEBUFFER_COMPLETE;
		if (status != GL_FRAMEBUFFER_COMPLETE) {
			LOG_error("Framebuffer incomplete: 0x%X\n", status);
		}

	} else {
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
	}

	if (alpha == 1) {
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	} else {
		glDisable(GL_BLEND);
	}

	if (src_texture != last_bound_texture) {
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, src_texture);
		last_bound_texture = src_texture;
	}
	glViewport(x, y, dst_width, dst_height);


	if (shader->texLocation >= 0)
		glUniform1i(shader->texLocation, 0);

	// Per-draw (not only on program change): the frame texture is recreated on
	// shader resets, so the unit-1 binding must follow the current id.
	if (shader->u_OrigTexture >= 0) {
		glUniform1i(shader->u_OrigTexture, 1);
		glActiveTexture(GL_TEXTURE0 + 1);
		glBindTexture(GL_TEXTURE_2D, orig_texture_gl);
		glActiveTexture(GL_TEXTURE0);
	}

	if (shader->texelSizeLocation >= 0)
		glUniform2fv(shader->texelSizeLocation, 1, texelSize);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	last_program = shader_program;
}

typedef struct {
	SDL_Surface* loaded_effect;
	SDL_Surface* loaded_overlay;
	int effect_ready;
	int overlay_ready;
} FramePreparation;

static FramePreparation frame_prep = {0};

// One pass of the effect/overlay loading: PrepareFrameThread's loop, and once
// on the main thread before the first frame so that frame already has them.
static void prepareFrame(void) {
	updateEffect();

	// Check effectUpdated flag with mutex
	pthread_mutex_lock(&video_prep_mutex);
	int effect_updated = effectUpdated;
	pthread_mutex_unlock(&video_prep_mutex);

	if (effect_updated) {
		LOG_info("effect updated %s\n", effect_path);
		if (effect_path) {
			SDL_Surface* tmp = IMG_Load(effect_path);
			SDL_Surface* converted = NULL;
			if (tmp) {
				converted = SDL_ConvertSurfaceFormat(tmp, SDL_PIXELFORMAT_RGBA32, 0);
				SDL_FreeSurface(tmp);
			}

			pthread_mutex_lock(&video_prep_mutex);
			SDL_Surface* old = frame_prep.loaded_effect;
			frame_prep.loaded_effect = converted;
			effectUpdated = 0;
			frame_prep.effect_ready = 1;
			pthread_mutex_unlock(&video_prep_mutex);
			// PLAT_GL_Swap only touches loaded_* while holding the mutex
			SDL_FreeSurface(old);
		} else {
			pthread_mutex_lock(&video_prep_mutex);
			SDL_Surface* old = frame_prep.loaded_effect;
			frame_prep.loaded_effect = 0;
			effectUpdated = 0;
			frame_prep.effect_ready = 1;
			pthread_mutex_unlock(&video_prep_mutex);
			SDL_FreeSurface(old);
		}
	}

	// Check if effect is disabled
	pthread_mutex_lock(&video_prep_mutex);
	int effect_type = effect.type;
	SDL_Surface* loaded_effect = frame_prep.loaded_effect;
	pthread_mutex_unlock(&video_prep_mutex);

	if (effect_type == EFFECT_NONE && loaded_effect != 0) {
		pthread_mutex_lock(&video_prep_mutex);
		SDL_Surface* old = frame_prep.loaded_effect;
		frame_prep.loaded_effect = 0;
		frame_prep.effect_ready = 1;
		pthread_mutex_unlock(&video_prep_mutex);
		SDL_FreeSurface(old);
	}

	// Check overlayUpdated flag with mutex
	pthread_mutex_lock(&video_prep_mutex);
	int overlay_updated = overlayUpdated;
	pthread_mutex_unlock(&video_prep_mutex);

	if (overlay_updated) {
		LOG_info("overlay updated\n");
		// Copy the path: PLAT_setOverlay may replace it on the main thread
		// while IMG_Load runs.
		char path[MAX_PATH];
		pthread_mutex_lock(&video_prep_mutex);
		int have_path = overlay_path != NULL;
		if (have_path)
			snprintf(path, sizeof(path), "%s", overlay_path);
		pthread_mutex_unlock(&video_prep_mutex);
		if (have_path) {
			SDL_Surface* tmp = path[0] ? IMG_Load(path) : NULL;
			SDL_Surface* converted = NULL;
			if (tmp) {
				converted = SDL_ConvertSurfaceFormat(tmp, SDL_PIXELFORMAT_RGBA32, 0);
				SDL_FreeSurface(tmp);
			}

			pthread_mutex_lock(&video_prep_mutex);
			SDL_Surface* old = frame_prep.loaded_overlay;
			frame_prep.loaded_overlay = converted;
			frame_prep.overlay_ready = 1;
			overlayUpdated = 0;
			pthread_mutex_unlock(&video_prep_mutex);
			SDL_FreeSurface(old);
		} else {
			pthread_mutex_lock(&video_prep_mutex);
			SDL_Surface* old = frame_prep.loaded_overlay;
			frame_prep.loaded_overlay = 0;
			frame_prep.overlay_ready = 1;
			overlayUpdated = 0;
			pthread_mutex_unlock(&video_prep_mutex);
			SDL_FreeSurface(old);
		}
	}
}

static int prepareFrameThread(void* data) {
	PWR_pinHelperThread();
	while (1) {
		prepareFrame();
		SDL_Delay(120);
	}
	return 0;
}

static SDL_Thread* prepare_thread = NULL;

void PLAT_GL_Swap() {
	if (vid_hold_frames) {
		SDL_Delay(16); // the vsync the skipped swap would have waited for
		return;
	}
	VID_captureCheck();

	if (prepare_thread == NULL) {
		// the first frame waits for the overlay and effect instead of going up
		// without them
		prepareFrame();
		prepare_thread = SDL_CreateThread(prepareFrameThread, "PrepareFrameThread", NULL);

		if (prepare_thread == NULL) {
			LOG_error("Error creating background thread: %s\n", SDL_GetError());
			return;
		}
	}

	// Every frame: the game rect leaves the letterbox bars to whatever the buffer
	// held (a toast, a resume screenshot). On these tile GPUs the clear costs
	// nothing measurable.
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

	if (!vid_hwr.frame_ready && (!vid.blit || !vid.blit->src)) {
		return;
	}

	// vid.blit is NULL after the in-game menu, and quitting from it captures the
	// screen through here
	SDL_Rect dst_rect = {0, 0, vid_device_width, vid_device_height};
	if (vid.blit)
		VID_setRectToAspectRatio(&dst_rect);
	// A GPU core's frame still arrives after vid.blit is gone
	const int frame_w = vid.blit ? vid.blit->src_w : (int)vid_hwr.frame_w;
	const int frame_h = vid.blit ? vid.blit->src_h : (int)vid_hwr.frame_h;

	SDL_GL_MakeCurrent(vid.window, vid.gl_context);

	static GLuint effect_tex = 0;
	static int effect_w = 0, effect_h = 0;
	static GLuint overlay_tex = 0;
	static int overlay_w = 0, overlay_h = 0;

	static GLuint src_texture = 0;
	static int src_w_last = 0, src_h_last = 0;
	static int last_w = 0, last_h = 0;

	if (vid_shader_reset_requested) {
		if (src_texture) {
			glDeleteTextures(1, &src_texture);
			src_texture = 0;
		}
		src_w_last = src_h_last = 0;
		last_w = last_h = 0;
		if (effect_tex) {
			glDeleteTextures(1, &effect_tex);
			effect_tex = 0;
			effect_w = effect_h = 0;
			// Force reload by marking as ready again if effect is active
			pthread_mutex_lock(&video_prep_mutex);
			if (effect.type != EFFECT_NONE) {
				frame_prep.effect_ready = 1;
			}
			pthread_mutex_unlock(&video_prep_mutex);
		}
		if (overlay_tex) {
			glDeleteTextures(1, &overlay_tex);
			overlay_tex = 0;
			overlay_w = overlay_h = 0;
			// Force reload if we had an overlay
			pthread_mutex_lock(&video_prep_mutex);
			if (frame_prep.loaded_overlay) {
				frame_prep.overlay_ready = 1;
			}
			pthread_mutex_unlock(&video_prep_mutex);
		}
		vid_reload_shader_textures = 1;
	}

	// Check if effect / overlay need updating. The mutex stays held across the
	// uploads: PrepareFrameThread frees a replaced surface right after swapping
	// it out, so its pixels are only valid while the lock is held.
	pthread_mutex_lock(&video_prep_mutex);
	if (frame_prep.effect_ready) {
		SDL_Surface* loaded_effect = frame_prep.loaded_effect;
		if (loaded_effect) {
			if (!effect_tex)
				glGenTextures(1, &effect_tex);
			glBindTexture(GL_TEXTURE_2D, effect_tex);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, loaded_effect->w, loaded_effect->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, loaded_effect->pixels);
			effect_w = loaded_effect->w;
			effect_h = loaded_effect->h;
		} else {
			if (effect_tex) {
				glDeleteTextures(1, &effect_tex);
			}
			effect_tex = 0;
		}
		frame_prep.effect_ready = 0;
	}

	if (frame_prep.overlay_ready) {
		SDL_Surface* loaded_overlay = frame_prep.loaded_overlay;
		if (loaded_overlay) {
			if (!overlay_tex)
				glGenTextures(1, &overlay_tex);
			glBindTexture(GL_TEXTURE_2D, overlay_tex);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, loaded_overlay->w, loaded_overlay->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, loaded_overlay->pixels);
			overlay_w = loaded_overlay->w;
			overlay_h = loaded_overlay->h;

		} else {
			if (overlay_tex) {
				glDeleteTextures(1, &overlay_tex);
			}
			overlay_tex = 0;
		}
		frame_prep.overlay_ready = 0;
	}
	pthread_mutex_unlock(&video_prep_mutex);

	GLuint frame_tex = src_texture;
	int hwr_direct = 0;
	if (vid_hwr.frame_ready) {
		// GPU core: the frame is already a texture; only its filtering follows
		// the pipeline's settings (same rule as the CPU-upload texture). With no
		// shader passes the FBO's (or external DMA-BUF's) texture goes straight
		// to the screen; shader passes need an opaque upright copy_tex first.
		hwr_direct = nrofshaders == 0 && VID_hwrPresentReady();
		if (!hwr_direct) {
			if (vid_hwr.ext_tex && VID_hwrPresentReady()) {
				// Copy external DMA-BUF texture through vid_hwr.present_program to force
				// alpha = 1.0 (PPSSPP leaves 0 on 2D screens) without FBO-readback on EGLImage.
				if (vid_hwr.copy_w != vid_hwr.frame_w || vid_hwr.copy_h != vid_hwr.frame_h) {
					VID_hwrDeleteCopy();
					vid_hwr.copy_w = vid_hwr.frame_w;
					vid_hwr.copy_h = vid_hwr.frame_h;
				}
				glUseProgram(vid_hwr.present_program);
				glUniform4f(vid_hwr.present_uvmap, 0.0f, 0.0f, 1.0f, 1.0f);
				glUniform4f(vid_hwr.present_uvclamp, 0.0f, 0.0f, 1.0f, 1.0f);
				Shader copy_sh = {
					.srcw = vid_hwr.frame_w,
					.srch = vid_hwr.frame_h,
					.texw = vid_hwr.frame_w,
					.texh = vid_hwr.frame_h,
					.updated = (vid_hwr.copy_tex == 0),
					SHADER_NO_UNIFORMS,
				};
				runShaderPass(vid_hwr.ext_tex, vid_hwr.present_program, &vid_hwr.copy_tex,
							  0, 0, vid_hwr.frame_w, vid_hwr.frame_h, &copy_sh, 0,
							  nrofshaders > 0 ? shaders[0]->filter : vid_final_scale_filter);
				vid_hwr.copy_valid = 1;
			} else if (!vid_hwr.ext_tex) {
				VID_hwrUpdateCopy();
			}
		}
		frame_tex = hwr_direct ? (vid_hwr.ext_tex ? vid_hwr.ext_tex : vid_hwr.color_tex) : (vid_hwr.copy_tex ? vid_hwr.copy_tex : vid_hwr.ext_tex);
		glBindTexture(GL_TEXTURE_2D, frame_tex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, nrofshaders > 0 ? shaders[0]->filter : vid_final_scale_filter);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, nrofshaders > 0 ? shaders[0]->filter : vid_final_scale_filter);
	} else {
		if (!src_texture || vid_reload_shader_textures) {
			if (src_texture == 0)
				glGenTextures(1, &src_texture);
			glBindTexture(GL_TEXTURE_2D, src_texture);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, nrofshaders > 0 ? shaders[0]->filter : vid_final_scale_filter);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, nrofshaders > 0 ? shaders[0]->filter : vid_final_scale_filter);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		}
		glBindTexture(GL_TEXTURE_2D, src_texture);
		if (vid.blit->src_w != src_w_last || vid.blit->src_h != src_h_last || vid_reload_shader_textures) {
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, vid.blit->src_w, vid.blit->src_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, vid.blit->src);
			src_w_last = vid.blit->src_w;
			src_h_last = vid.blit->src_h;
		} else {
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, vid.blit->src_w, vid.blit->src_h, GL_RGBA, GL_UNSIGNED_BYTE, vid.blit->src);
		}
		// again: a shader reset replaces the texture above
		frame_tex = src_texture;
	}
	// Mid-frame GL work above may have changed the unit-0 binding.
	vid_hwr.state_dirty = vid_hwr.state_dirty || vid_hwr.frame_ready;

	last_w = frame_w;
	last_h = frame_h;

	orig_texture_gl = frame_tex;
	orig_frame_w = frame_w;
	orig_frame_h = frame_h;

	for (int i = 0; i < nrofshaders; i++) {
		int src_w = last_w;
		int src_h = last_h;
		int dst_w = src_w * shaders[i]->scale;
		int dst_h = src_h * shaders[i]->scale;

		if (shaders[i]->scale == 9) {
			dst_w = dst_rect.w;
			dst_h = dst_rect.h;
		}

		if (vid_reload_shader_textures) {
			int real_input_w = (i == 0) ? frame_w : last_w;
			int real_input_h = (i == 0) ? frame_h : last_h;

			shaders[i]->srcw = shaders[i]->srctype == 0 ? frame_w : shaders[i]->srctype == 2 ? dst_rect.w
																							 : real_input_w;
			shaders[i]->srch = shaders[i]->srctype == 0 ? frame_h : shaders[i]->srctype == 2 ? dst_rect.h
																							 : real_input_h;
			shaders[i]->texw = shaders[i]->scaletype == 0 ? frame_w : shaders[i]->scaletype == 2 ? dst_rect.w
																								 : real_input_w;
			shaders[i]->texh = shaders[i]->scaletype == 0 ? frame_h : shaders[i]->scaletype == 2 ? dst_rect.h
																								 : real_input_h;
		}

		static int shaderinfocount = 0;
		static int shaderinfoscreen = 0;
		if (shaderinfocount > 600 && shaderinfoscreen == i) {
			currentshaderpass = i + 1;
			currentshadertexw = shaders[i]->texw;
			currentshadertexh = shaders[i]->texh;
			currentshadersrcw = shaders[i]->srcw;
			currentshadersrch = shaders[i]->srch;
			currentshaderdstw = dst_w;
			currentshaderdsth = dst_h;
			shaderinfocount = 0;
			shaderinfoscreen++;
			if (shaderinfoscreen >= nrofshaders)
				shaderinfoscreen = 0;
		}
		shaderinfocount++;

		if (shaders[i]->shader_p) {
			runShaderPass(
				(i == 0) ? frame_tex : shaders[i - 1]->texture,
				shaders[i]->shader_p,
				&shaders[i]->texture,
				0, 0, dst_w, dst_h,
				shaders[i],
				0,
				(i == nrofshaders - 1) ? vid_final_scale_filter : shaders[i + 1]->filter);
		} else {
			runShaderPass(
				(i == 0) ? frame_tex : shaders[i - 1]->texture,
				g_noshader,
				&shaders[i]->texture,
				0, 0, dst_w, dst_h,
				shaders[i],
				0,
				(i == nrofshaders - 1) ? vid_final_scale_filter : shaders[i + 1]->filter);
		}

		last_w = dst_w;
		last_h = dst_h;
	}

	if (nrofshaders > 0) {
		runShaderPass(
			shaders[nrofshaders - 1]->texture,
			g_shader_default,
			NULL,
			dst_rect.x, dst_rect.y, dst_rect.w, dst_rect.h,
			&(Shader){.srcw = last_w, .srch = last_h, .texw = last_w, .texh = last_h, SHADER_NO_UNIFORMS},
			0, GL_NONE);
	} else if (hwr_direct) {
		GLfloat sx = (GLfloat)vid_hwr.frame_w / vid_hwr.w;
		GLfloat sy = (GLfloat)vid_hwr.frame_h / vid_hwr.h;
		glUseProgram(vid_hwr.present_program);
		if (vid_hwr.frame_flip)
			glUniform4f(vid_hwr.present_uvmap, 0.0f, 0.0f, sx, sy);
		else
			glUniform4f(vid_hwr.present_uvmap, 0.0f, sy, sx, -sy);
		GLfloat hx = 0.5f / vid_hwr.w, hy = 0.5f / vid_hwr.h;
		glUniform4f(vid_hwr.present_uvclamp, hx, hy, sx - hx, sy - hy);
		runShaderPass(frame_tex,
					  vid_hwr.present_program,
					  NULL,
					  dst_rect.x, dst_rect.y, dst_rect.w, dst_rect.h,
					  &(Shader){.srcw = vid_hwr.frame_w, .srch = vid_hwr.frame_h, .texw = vid_hwr.w, .texh = vid_hwr.h, SHADER_NO_UNIFORMS},
					  0, GL_NONE);
	} else {
		runShaderPass(frame_tex,
					  g_shader_default,
					  NULL,
					  dst_rect.x, dst_rect.y, dst_rect.w, dst_rect.h,
					  &(Shader){.srcw = frame_w, .srch = frame_h, .texw = frame_w, .texh = frame_h, SHADER_NO_UNIFORMS},
					  0, GL_NONE);
	}

	if (effect_tex) {
		runShaderPass(
			effect_tex,
			g_shader_overlay,
			NULL,
			dst_rect.x, dst_rect.y, effect_w, effect_h,
			&(Shader){.srcw = effect_w, .srch = effect_h, .texw = effect_w, .texh = effect_h, SHADER_NO_UNIFORMS},
			1, GL_NONE);
	}

	if (overlay_tex) {
		runShaderPass(
			overlay_tex,
			g_shader_overlay,
			NULL,
			0, 0, vid_device_width, vid_device_height,
			&(Shader){.srcw = frame_w, .srch = frame_h, .texw = overlay_w, .texh = overlay_h, SHADER_NO_UNIFORMS},
			1, GL_NONE);
	}

	// Debug HUD over a GPU core's frame (software cores draw it into the frame)
	if (vid_hwr.frame_ready && vid_hwr.hud_tex) {
		runShaderPass(
			vid_hwr.hud_tex,
			g_shader_overlay,
			NULL,
			dst_rect.x, dst_rect.y, dst_rect.w, dst_rect.h,
			&(Shader){.srcw = vid_hwr.hud_w, .srch = vid_hwr.hud_h, .texw = vid_hwr.hud_w, .texh = vid_hwr.hud_h, SHADER_NO_UNIFORMS},
			1, GL_NONE);
	}

	// Render notification overlay if present (texture pre-allocated in PLAT_initShaders)
	if (vid_notif.dirty && vid_notif.surface) {
		glBindTexture(GL_TEXTURE_2D, vid_notif.tex);
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, vid_notif.surface->w, vid_notif.surface->h, GL_RGBA, GL_UNSIGNED_BYTE, vid_notif.surface->pixels);
		vid_notif.dirty = 0;
	}

	if (vid_clean_capture) {
		vid_clean_pixels = PLAT_GL_screenCapture(&vid_clean_w, &vid_clean_h);
	} else if (vid_notif.tex && vid_notif.surface) {
		runShaderPass(
			vid_notif.tex,
			g_shader_overlay,
			NULL,
			vid_notif.x, vid_notif.y, vid_notif.tex_w, vid_notif.tex_h,
			&(Shader){.srcw = vid_notif.tex_w, .srch = vid_notif.tex_h, .texw = vid_notif.tex_w, .texh = vid_notif.tex_h, SHADER_NO_UNIFORMS},
			1, GL_NONE);
	}

	VID_captureWrite();
	SDL_GL_SwapWindow(vid.window);

	frame_count++;
	vid_reload_shader_textures = 0;
	vid_shader_reset_requested = 0;
}
