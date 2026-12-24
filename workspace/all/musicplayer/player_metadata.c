// Track tags and embedded cover art: ID3, M4A, FLAC and Vorbis comments.
#include "player_internal.h"
#include "player_decoders.h"
#include "tag_meta.h"
#include <SDL2/SDL_image.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


// ============ METADATA PARSING ============

// Helper: read syncsafe integer (ID3v2)
static uint32_t read_syncsafe_int(const uint8_t* data) {
	return ((uint32_t)(data[0] & 0x7F) << 21) |
		   ((uint32_t)(data[1] & 0x7F) << 14) |
		   ((uint32_t)(data[2] & 0x7F) << 7) |
		   ((uint32_t)(data[3] & 0x7F));
}

// Helper: copy string, trimming trailing spaces
static void copy_metadata_string(char* dest, const char* src, size_t max_len) {
	if (!src || !dest || max_len == 0)
		return;

	size_t len = strlen(src);
	if (len >= max_len)
		len = max_len - 1;

	memcpy(dest, src, len);
	dest[len] = '\0';

	// Trim trailing spaces and nulls
	while (len > 0 && (dest[len - 1] == ' ' || dest[len - 1] == '\0')) {
		dest[--len] = '\0';
	}
}

// ID3v1 has no encoding field: taggers that cannot store a title in Latin-1
// write '?' for every character it could not represent, so a field made only
// of '?' and spaces carries no information and must not replace a real one.
static bool id3v1_is_placeholder(const char* s) {
	bool any = false;
	for (; *s; s++) {
		if (*s == '?')
			any = true;
		else if (*s != ' ')
			return false;
	}
	return any;
}

// Copy one 30-byte ID3v1 field into dest when it holds real text
static void id3v1_field(char* dest, size_t dest_size, const uint8_t* field) {
	char buf[31];
	memcpy(buf, field, 30);
	buf[30] = '\0';
	if (!id3v1_is_placeholder(buf))
		copy_metadata_string(dest, buf, dest_size);
}

static void parse_id3v1(const char* filepath) {
	FILE* f = fopen(filepath, "rb");
	if (!f)
		return;

	// Seek to last 128 bytes
	if (fseek(f, -128, SEEK_END) != 0) {
		fclose(f);
		return;
	}

	uint8_t tag[128];
	if (fread(tag, 1, 128, f) != 128) {
		fclose(f);
		return;
	}
	fclose(f);

	// Check for "TAG" header
	if (tag[0] != 'T' || tag[1] != 'A' || tag[2] != 'G') {
		return;
	}

	// ID3v1 layout: TAG(3) + Title(30) + Artist(30) + Album(30) + Year(4) + Comment(30) + Genre(1)

	// Title (bytes 3-32). Only fill when empty: an ID3v2 title wins.
	if (player.track_info.title[0] == '\0')
		id3v1_field(player.track_info.title, sizeof(player.track_info.title), &tag[3]);

	// Artist (bytes 33-62)
	if (player.track_info.artist[0] == '\0')
		id3v1_field(player.track_info.artist, sizeof(player.track_info.artist), &tag[33]);

	// Album (bytes 63-92)
	if (player.track_info.album[0] == '\0')
		id3v1_field(player.track_info.album, sizeof(player.track_info.album), &tag[63]);
}

// Whether player.album_art is a front cover (ID3/FLAC picture type 3)
bool album_art_is_front = false;

// Adopt an embedded picture as the album art. The first picture is kept until
// a front cover turns up, which then wins over any other picture type.
static void adopt_embedded_picture(const uint8_t* data, size_t size, uint32_t type) {
	if (!data || size == 0)
		return;
	bool is_front = type == TAG_PICTURE_FRONT_COVER;
	if (player.album_art && (album_art_is_front || !is_front))
		return;
	SDL_RWops* rw = SDL_RWFromConstMem(data, (int)size);
	if (!rw)
		return;
	SDL_Surface* art = IMG_Load_RW(rw, 1); // 1 = auto-close RWops
	if (!art)
		return;
	if (player.album_art)
		SDL_FreeSurface(player.album_art);
	player.album_art = art;
	album_art_is_front = is_front;
}

// Title/artist/album text frames and APIC pictures of an ID3v2 tag
static void id3v2_frame(const char* frame_id, const uint8_t* frame_data, size_t frame_size, void* ctx) {
	(void)ctx;
	// Process text frames (TIT2, TPE1, TALB, etc.)
	if (frame_id[0] == 'T' && frame_size > 1) {
		uint8_t encoding = frame_data[0];
		char temp[256];
		TagMeta_id3Text(encoding, &frame_data[1], frame_size - 1, temp, sizeof(temp));

		// Assign to appropriate field
		if (strcmp(frame_id, "TIT2") == 0 && temp[0]) { // Title
			copy_metadata_string(player.track_info.title, temp, sizeof(player.track_info.title));
		} else if (strcmp(frame_id, "TPE1") == 0 && temp[0]) { // Artist
			copy_metadata_string(player.track_info.artist, temp, sizeof(player.track_info.artist));
		} else if (strcmp(frame_id, "TALB") == 0 && temp[0]) { // Album
			copy_metadata_string(player.track_info.album, temp, sizeof(player.track_info.album));
		}
	}
	// Process APIC frame (album art)
	else if (strcmp(frame_id, "APIC") == 0) {
		const uint8_t* image;
		size_t image_size;
		uint32_t pic_type;
		if (TagMeta_id3Picture(frame_data, frame_size, &image, &image_size, &pic_type))
			adopt_embedded_picture(image, image_size, pic_type);
	}
}

// Parse ID3v2 tag (at beginning of file)
static void parse_id3v2(const char* filepath) {
	FILE* f = fopen(filepath, "rb");
	if (!f)
		return;

	uint8_t header[10];
	if (fread(header, 1, 10, f) != 10) {
		fclose(f);
		return;
	}

	// Check for "ID3" header
	if (header[0] != 'I' || header[1] != 'D' || header[2] != '3') {
		fclose(f);
		return;
	}

	uint8_t version_major = header[3]; // 3 = ID3v2.3, 4 = ID3v2.4
	uint8_t flags = header[5];
	uint32_t tag_size = read_syncsafe_int(&header[6]);

	// Cap the allocation: the syncsafe field allows up to 256MB, which an
	// untrusted file could demand on a small-RAM handheld. Real ID3v2 tags
	// (art included) are well under a few MB.
	if (tag_size == 0 || tag_size > 8 * 1024 * 1024) {
		fclose(f);
		return;
	}

	// Read entire tag
	uint8_t* tag_data = malloc(tag_size);
	if (!tag_data) {
		fclose(f);
		return;
	}

	if (fread(tag_data, 1, tag_size, f) != tag_size) {
		free(tag_data);
		fclose(f);
		return;
	}
	fclose(f);

	// Parse frames (extended header, unsynchronisation and data length
	// indicators handled by the shared walker)
	TagMeta_id3Frames(version_major, flags, tag_data, tag_size, id3v2_frame, NULL);

	free(tag_data);
}

// Parse MP3 metadata (ID3v2 first, then ID3v1 as fallback)
void parse_mp3_metadata(const char* filepath) {
	// Try ID3v2 first (more modern, more info)
	parse_id3v2(filepath);

	// Fall back to ID3v1 for any missing fields
	if (player.track_info.artist[0] == '\0' || player.track_info.album[0] == '\0') {
		parse_id3v1(filepath);
	}
}

// Parse M4A metadata from the already-opened decoder
void parse_m4a_metadata(void) {
	if (player.stream_decoder.format != AUDIO_FORMAT_M4A || !player.stream_decoder.decoder) {
		return;
	}

	M4ADecoder* m4a = (M4ADecoder*)player.stream_decoder.decoder;

	// Copy metadata from minimp4's parsed tags
	if (m4a->mp4.tag.title && m4a->mp4.tag.title[0]) {
		copy_metadata_string(player.track_info.title, (const char*)m4a->mp4.tag.title,
							 sizeof(player.track_info.title));
	}

	if (m4a->mp4.tag.artist && m4a->mp4.tag.artist[0]) {
		copy_metadata_string(player.track_info.artist, (const char*)m4a->mp4.tag.artist,
							 sizeof(player.track_info.artist));
	}

	if (m4a->mp4.tag.album && m4a->mp4.tag.album[0]) {
		copy_metadata_string(player.track_info.album, (const char*)m4a->mp4.tag.album,
							 sizeof(player.track_info.album));
	}

	// Load cover art if present
	if (m4a->mp4.tag.cover && m4a->mp4.tag.cover_size > 0 && player.album_art == NULL) {
		SDL_RWops* rw = SDL_RWFromConstMem(m4a->mp4.tag.cover, m4a->mp4.tag.cover_size);
		if (rw) {
			SDL_Surface* art = IMG_Load_RW(rw, 1); // 1 = auto-close RWops
			if (art) {
				player.album_art = art;
			}
		}
	}
}

// Apply one "KEY=value" Vorbis comment (FLAC, Ogg Vorbis, Opus). The first
// non-empty value of a field wins; ALBUMARTIST fills in a missing ARTIST.
void apply_vorbis_comment(TagContext* ctx, const char* comment, size_t len) {
	const char* value;
	size_t value_len;
	TagField field = TagMeta_vorbisField(comment, len, &value, &value_len);
	if (field == TAG_FIELD_NONE)
		return;

	if (field == TAG_FIELD_PICTURE) {
		if (!ctx->adopt_art)
			return;
		const uint8_t* image;
		size_t image_size;
		uint32_t type;
		uint8_t* block = TagMeta_decodeBlockPicture(value, value_len, &image, &image_size, &type);
		if (block) {
			adopt_embedded_picture(image, image_size, type);
			free(block);
		}
		return;
	}

	char text[256];
	size_t n = value_len < sizeof(text) - 1 ? value_len : sizeof(text) - 1;
	memcpy(text, value, n);
	text[n] = '\0';

	TrackInfo* info = ctx->info;
	switch (field) {
	case TAG_FIELD_TITLE:
		if (!ctx->have_title) {
			copy_metadata_string(info->title, text, sizeof(info->title));
			ctx->have_title = true;
		}
		break;
	case TAG_FIELD_ARTIST:
		if (!ctx->have_artist || ctx->artist_from_album_artist) {
			copy_metadata_string(info->artist, text, sizeof(info->artist));
			ctx->have_artist = true;
			ctx->artist_from_album_artist = false;
		}
		break;
	case TAG_FIELD_ALBUM_ARTIST:
		if (!ctx->have_artist) {
			copy_metadata_string(info->artist, text, sizeof(info->artist));
			ctx->have_artist = true;
			ctx->artist_from_album_artist = true;
		}
		break;
	case TAG_FIELD_ALBUM:
		if (!ctx->have_album) {
			copy_metadata_string(info->album, text, sizeof(info->album));
			ctx->have_album = true;
		}
		break;
	default:
		break;
	}
}

// FLAC metadata callback (pUserData is a TagContext)
void flac_metadata_callback(void* pUserData, drflac_metadata* pMetadata) {
	TagContext* ctx = pUserData;

	if (pMetadata->type == DRFLAC_METADATA_BLOCK_TYPE_VORBIS_COMMENT) {
		drflac_vorbis_comment_iterator it;
		drflac_init_vorbis_comment_iterator(&it, pMetadata->data.vorbis_comment.commentCount,
											pMetadata->data.vorbis_comment.pComments);
		drflac_uint32 comment_len;
		const char* comment;
		while ((comment = drflac_next_vorbis_comment(&it, &comment_len)) != NULL)
			apply_vorbis_comment(ctx, comment, comment_len);
	} else if (pMetadata->type == DRFLAC_METADATA_BLOCK_TYPE_PICTURE && ctx->adopt_art) {
		// pPictureData is only valid inside this callback; NULL when dr_flac
		// could not allocate it (then there is nothing to load)
		adopt_embedded_picture(pMetadata->data.picture.pPictureData,
							   pMetadata->data.picture.pictureDataSize, pMetadata->data.picture.type);
	}
}
