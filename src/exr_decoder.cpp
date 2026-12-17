// Define the tinyexr implementation in this translation unit only.
#define TINYEXR_IMPLEMENTATION
#include "tinyexr.h"

#include "exr_decoder.h"
#include "lcms2.h"
#include <cstring>
#include <cstdlib>
#include <algorithm>

static cmsHPROFILE getEXRInputProfile(const EXRHeader& header);

// ── Helpers ───────────────────────────────────────────────────────────────────

// Find the first EXR channel whose name matches one of the given targets.
// Matches exact names ("R") and dotted-suffix names ("diffuse.R", "layer.R").
static int findEXRChannel(const EXRHeader& hdr,
                          std::initializer_list<const char*> targets)
{
	for (const char* target : targets) {
		size_t tlen = strlen(target);
		for (int i = 0; i < hdr.num_channels; ++i) {
			const char* cname = hdr.channels[i].name;
			if (strcmp(cname, target) == 0)
				return i;
			size_t clen = strlen(cname);
			if (clen > tlen + 1 &&
			    cname[clen - tlen - 1] == '.' &&
			    strcmp(cname + clen - tlen, target) == 0)
				return i;
		}
	}
	return -1;
}

// ── ExrDecoderImpl ────────────────────────────────────────────────────────────

bool ExrDecoderImpl::loadImage(const char* path) {
	img_buf.clear();
	channel_map.clear();
	icc_profile.clear();
	channels    = 0;
	current_row = 0;

	// ── Parse header ─────────────────────────────────────────────────────────
	EXRVersion version;
	if (ParseEXRVersionFromFile(&version, path) != TINYEXR_SUCCESS)
		return false;
	if (version.multipart)
		return false;  // multi-part not yet supported

	EXRHeader header;
	InitEXRHeader(&header);
	const char* err = nullptr;
	if (ParseEXRHeaderFromFile(&header, &version, path, &err) != TINYEXR_SUCCESS) {
		FreeEXRErrorMessage(err);
		return false;
	}

	cmsHPROFILE profile = getEXRInputProfile(header);

	cmsUInt32Number profile_size = 0;
	cmsSaveProfileToMem(profile, nullptr, &profile_size);
	icc_profile.resize(profile_size);
	cmsSaveProfileToMem(profile, icc_profile.data(), &profile_size);
	cmsCloseProfile(profile);

	// Request all channels as FLOAT32 so we get a uniform type back.
	for (int c = 0; c < header.num_channels; ++c)
		header.requested_pixel_types[c] = TINYEXR_PIXELTYPE_FLOAT;

	// ── Load image ────────────────────────────────────────────────────────────
	EXRImage image;
	InitEXRImage(&image);
	if (LoadEXRImageFromFile(&image, &header, path, &err) != TINYEXR_SUCCESS) {
		FreeEXRErrorMessage(err);
		FreeEXRHeader(&header);
		return false;
	}

	width  = image.width;
	height = image.height;

	// ── Channel mapping ───────────────────────────────────────────────────────
	// Try RGB(A), then luminance Y, then all channels in EXR order.
	int r_idx = findEXRChannel(header, {"R", "r"});
	int g_idx = findEXRChannel(header, {"G", "g"});
	int b_idx = findEXRChannel(header, {"B", "b"});
	int a_idx = findEXRChannel(header, {"A", "a"});
	int y_idx = findEXRChannel(header, {"Y", "y"});

	if (r_idx != -1 && g_idx != -1 && b_idx != -1) {
		channel_map.push_back(r_idx);
		channel_map.push_back(g_idx);
		channel_map.push_back(b_idx);
		if (a_idx != -1)
			channel_map.push_back(a_idx);
	} else if (y_idx != -1) {
		channel_map.push_back(y_idx);
	} else {
		// Unknown layout: expose all channels in EXR order.
		channel_map.resize(size_t(image.num_channels));
		for (int c = 0; c < image.num_channels; ++c) channel_map[size_t(c)] = c;
	}
	channels = int(channel_map.size());

	// ── Interleave: SOA (per-channel planes) → AOS (interleaved) ─────────────
	size_t npix = size_t(width) * size_t(height);
	img_buf.resize(npix * size_t(channels));

	for (int c = 0; c < channels; ++c) {
		const float* src = reinterpret_cast<const float*>(
			image.images[size_t(channel_map[size_t(c)])]);
		for (size_t i = 0; i < npix; ++i)
			img_buf[i * size_t(channels) + size_t(c)] = src[i];
	}

	FreeEXRImage(&image);
	FreeEXRHeader(&header);
	return true;
}

bool ExrDecoderImpl::open(const char* path, int& w, int& h) {
	path_copy = path;
	if (!loadImage(path)) return false;
	w = width;
	h = height;
	return true;
}

// Native byte row size (float planes): used by the default float conversion in
// ImageDecoderImpl, but since we override readRows(float*) directly this is
// only relevant for external inspection.
size_t ExrDecoderImpl::rowSize() const {
	return size_t(width) * size_t(channels) * sizeof(float);
}

size_t ExrDecoderImpl::readRowsRaw(int rows, uint8_t* buf) {
	if (img_buf.empty() || current_row >= height) return 0;
	size_t row_floats = size_t(width) * size_t(channels);
	size_t row_bytes = row_floats * sizeof(float);
	int read = 0;
	while (read < rows && current_row < height) {
		std::memcpy(buf + size_t(read) * row_bytes,
		            img_buf.data() + size_t(current_row) * row_floats,
		            row_bytes);
		++read;
		++current_row;
	}
	return size_t(read);
}

size_t ExrDecoderImpl::readRows(int rows, float* buf) {
	if (img_buf.empty() || current_row >= height) return 0;
	size_t row_floats = size_t(width) * size_t(channels);
	int read = 0;
	while (read < rows && current_row < height) {
		std::memcpy(buf + size_t(read) * row_floats,
		            img_buf.data() + size_t(current_row) * row_floats,
		            row_floats * sizeof(float));
		++read;
		++current_row;
	}
	return size_t(read);
}

bool ExrDecoderImpl::finish() {
	img_buf.clear();
	img_buf.shrink_to_fit();
	return true;
}

bool ExrDecoderImpl::restart() {
	if (img_buf.empty()) {
		// Buffer was released by finish(); reload.
		if (!loadImage(path_copy.c_str())) return false;
	} else {
		current_row = 0;
	}
	return true;
}

int       ExrDecoderImpl::numChannels() const { return channels;             }
PixelType ExrDecoderImpl::pixelType()   const { return PixelType::FLOAT32;   }


// Helper to build a linear LittleCMS RGB profile from CIE xy coordinates
cmsHPROFILE createLinearProfileFromChromaticities(const float chrom[8]) {
    cmsCIExyY whitePoint = { chrom[6], chrom[7], 1.0 };
    cmsCIExyYTRIPLE primaries = {
        { chrom[0], chrom[1], 1.0 }, // Red
        { chrom[2], chrom[3], 1.0 }, // Green
        { chrom[4], chrom[5], 1.0 }  // Blue
    };

    cmsToneCurve* linearCurve = cmsBuildGamma(nullptr, 1.0);
    cmsToneCurve* transferFunctions[3] = { linearCurve, linearCurve, linearCurve };

    cmsHPROFILE profile = cmsCreateRGBProfile(&whitePoint, &primaries, transferFunctions);
    cmsFreeToneCurve(linearCurve);
    return profile;
}

// Extracts ACES flag or EXR chromaticities, falling back to Linear Rec.709 / sRGB
cmsHPROFILE getEXRInputProfile(const EXRHeader& header) {
    bool isACES = false;
    bool hasCustomChrom = false;
    float chrom[8] = {0};

    // Single pass through custom attributes
    for (int i = 0; i < header.num_custom_attributes; ++i) {
        const EXRAttribute& attr = header.custom_attributes[i];

        // 1. Check for acesImageContainerFlag (int == 1 -> ACES2065-1 / AP0)
        if (std::strcmp(attr.name, "acesImageContainerFlag") == 0 &&
            std::strcmp(attr.type, "int") == 0 &&
            attr.size == sizeof(int)) {
            int flag = 0;
            std::memcpy(&flag, attr.value, sizeof(int));
            if (flag == 1) {
                isACES = true;
                break; // ACES flag overrides chromaticities per SMPTE ST 2065-4
            }
        }

        // 2. Check for "chromaticities" attribute (8 floats)
        if (std::strcmp(attr.name, "chromaticities") == 0 &&
            std::strcmp(attr.type, "chromaticities") == 0 &&
            attr.size == 8 * sizeof(float)) {
            std::memcpy(chrom, attr.value, sizeof(chrom));
            hasCustomChrom = true;
        }
    }

    // Priority 1: ACES2065-1 (AP0 primaries, ~D60 whitepoint)
    if (isACES) {
        const float acesAP0Chrom[8] = {
            0.73470f,  0.26530f, // Red
            0.00000f,  1.00000f, // Green
            0.00010f, -0.07700f, // Blue
            0.32168f,  0.33767f  // White (ACES ~D60)
        };
        return createLinearProfileFromChromaticities(acesAP0Chrom);
    }

    // Priority 2: Explicit EXR chromaticities
    if (hasCustomChrom) {
        return createLinearProfileFromChromaticities(chrom);
    }

    // Priority 3: Fallback to Linear Rec.709 / sRGB (D65 whitepoint)
    const float rec709Chrom[8] = {
        0.6400f, 0.3300f, // Red
        0.3000f, 0.6000f, // Green
        0.1500f, 0.0600f, // Blue
        0.3127f, 0.3290f  // White (D65)
    };
    return createLinearProfileFromChromaticities(rec709Chrom);
}

bool      ExrDecoderImpl::hasICCProfile() const { return !icc_profile.empty(); }

const std::vector<uint8_t>& ExrDecoderImpl::getICCProfile() const {
	return icc_profile;
}
