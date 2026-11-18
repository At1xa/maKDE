/*
 * mak4-thumbnail [-c] file maxpixels
 * One video frame, or with -c the attached picture, fitted inside maxpixels,
 * for media Quick Look cannot open. Writes "mak4-thumbnail W H\n" and W*H
 * premultiplied BGRA pixels to stdout. The frame matches the ffmpeg command
 * it replaces: seek 20% in (or to the start), the most representative of 20
 * frames by the thumbnail filter's histogram rule, the stream's display
 * rotation, then a fit that keeps the aspect ratio.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libavutil/avstring.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>

#ifndef CANDIDATES
#define CANDIDATES 20
#endif
#define MAXSIDE 16384

typedef struct {
	AVFrame *frame;
	int hist[3 * 256];
} Candidate;

static void
die(const char *message)
{
	fprintf(stderr, "mak4-thumbnail: %s\n", message);
	exit(1);
}

/* A scaler from FRAME to W x H of FORMAT that converts with the frame's own
 * colour matrix and range, as ffmpeg's scale filter does. */
static struct SwsContext *
scaler(const AVFrame *frame, int w, int h, enum AVPixelFormat format)
{
	struct SwsContext *sws;
	const int *table, *inv;
	int srcrange, dstrange, brightness, contrast, saturation;

	sws = sws_getContext(frame->width, frame->height, frame->format, w, h,
	    format, SWS_BICUBIC, NULL, NULL, NULL);
	if (!sws)
		die("unsupported pixel format");
	if (frame->colorspace != AVCOL_SPC_UNSPECIFIED &&
	    sws_getColorspaceDetails(sws, (int **)&inv, &srcrange,
	    (int **)&table, &dstrange, &brightness, &contrast,
	    &saturation) >= 0) {
		if (frame->color_range != AVCOL_RANGE_UNSPECIFIED)
			srcrange = frame->color_range == AVCOL_RANGE_JPEG;
		sws_setColorspaceDetails(sws,
		    sws_getCoefficients(frame->colorspace), srcrange, table,
		    dstrange, brightness, contrast, saturation);
	}
	return sws;
}

/* An RGB24 copy of FRAME at W x H. */
static uint8_t *
convert(const AVFrame *frame, int w, int h)
{
	struct SwsContext *sws;
	uint8_t *rgb, *dst[4] = {0};
	int stride[4] = {0};

	if (!(rgb = malloc((size_t)w * h * 3)))
		die("out of memory");
	sws = scaler(frame, w, h, AV_PIX_FMT_RGB24);
	dst[0] = rgb;
	stride[0] = w * 3;
	sws_scale(sws, (const uint8_t *const *)frame->data, frame->linesize, 0,
	    frame->height, dst, stride);
	sws_freeContext(sws);
	return rgb;
}

/* vf_thumbnail: histograms of the decoded frame's own components. Planar
 * formats count each of the first three planes at its subsampled size,
 * deeper samples reduced to 8 bits; other formats are counted as RGB. */
static void
histogram(const AVFrame *frame, int *hist)
{
	const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(frame->format);
	uint8_t *rgb;
	size_t i, n = (size_t)frame->width * frame->height;
	int c, x, y, w, h, shift, v;

	memset(hist, 0, 3 * 256 * sizeof(*hist));
	if (d && (d->flags & AV_PIX_FMT_FLAG_PLANAR) &&
	    !(d->flags & AV_PIX_FMT_FLAG_RGB) && d->nb_components >= 3) {
		for (c = 0; c < 3; c++) {
			const AVComponentDescriptor *cd = &d->comp[c];

			w = c ? AV_CEIL_RSHIFT(frame->width, d->log2_chroma_w) :
			    frame->width;
			h = c ? AV_CEIL_RSHIFT(frame->height, d->log2_chroma_h) :
			    frame->height;
			shift = cd->depth > 8 ? cd->depth - 8 : 0;
			for (y = 0; y < h; y++) {
				const uint8_t *row = frame->data[cd->plane] +
				    (size_t)y * frame->linesize[cd->plane];

				for (x = 0; x < w; x++) {
					v = cd->depth > 8 ?
					    ((const uint16_t *)row)[x] >> shift :
					    row[x * cd->step + cd->offset];
					hist[c * 256 + (v & 255)]++;
				}
			}
		}
		return;
	}
	rgb = convert(frame, frame->width, frame->height);
	for (i = 0; i < n; i++) {
		hist[rgb[i * 3]]++;
		hist[256 + rgb[i * 3 + 1]]++;
		hist[512 + rgb[i * 3 + 2]]++;
	}
	free(rgb);
}

/* The candidate closest, by summed squared error, to the mean histogram. */
static int
representative(Candidate *c, int n)
{
	double mean[3 * 256] = {0}, err, best = HUGE_VAL, d;
	int i, j, pick = 0;

	for (i = 0; i < n; i++)
		for (j = 0; j < 3 * 256; j++)
			mean[j] += c[i].hist[j];
	for (j = 0; j < 3 * 256; j++)
		mean[j] /= n;
	for (i = 0; i < n; i++) {
		err = 0;
		for (j = 0; j < 3 * 256; j++) {
			d = c[i].hist[j] - mean[j];
			err += d * d;
		}
		if (err < best) {
			best = err;
			pick = i;
		}
	}
	return pick;
}

/* Up to WANT decoded frames of stream S from the current position, from
 * presentation time FROM (stream time base) on, as ffmpeg's input -ss. */
static int
decode(AVFormatContext *fmt, AVCodecContext *dec, int s, Candidate *c,
    int want, int64_t from)
{
	AVPacket *pkt = av_packet_alloc();
	AVFrame *frame = av_frame_alloc();
	int n = 0, eof = 0;

	if (!pkt || !frame)
		die("out of memory");
	while (n < want) {
		if (avcodec_receive_frame(dec, frame) == 0) {
			if (frame->best_effort_timestamp != AV_NOPTS_VALUE &&
			    frame->best_effort_timestamp < from) {
				av_frame_unref(frame);
				continue;
			}
			c[n].frame = av_frame_clone(frame);
			histogram(frame, c[n].hist);
			n++;
			av_frame_unref(frame);
			continue;
		}
		if (eof)
			break;
		if (av_read_frame(fmt, pkt) < 0) {
			eof = 1;
			avcodec_send_packet(dec, NULL);
			continue;
		}
		if (pkt->stream_index == s)
			avcodec_send_packet(dec, pkt);
		av_packet_unref(pkt);
	}
	av_frame_free(&frame);
	av_packet_free(&pkt);
	return n;
}

/* Rotates packed BGRA counter-clockwise by TURNS quarter turns. */
static uint8_t *
rotate(uint8_t *src, int *w, int *h, int turns)
{
	uint8_t *dst;
	int x, y, W = *w, H = *h, nx, ny, nw, nh;

	turns = ((turns % 4) + 4) % 4;
	if (!turns)
		return src;
	nw = turns % 2 ? H : W;
	nh = turns % 2 ? W : H;
	if (!(dst = malloc((size_t)nw * nh * 4)))
		die("out of memory");
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++) {
			if (turns == 1) {
				nx = y;
				ny = W - 1 - x;
			} else if (turns == 2) {
				nx = W - 1 - x;
				ny = H - 1 - y;
			} else {
				nx = H - 1 - y;
				ny = x;
			}
			memcpy(dst + ((size_t)ny * nw + nx) * 4,
			    src + ((size_t)y * W + x) * 4, 4);
		}
	free(src);
	*w = nw;
	*h = nh;
	return dst;
}

/* GROW fits the picture to MAX either way; otherwise it only shrinks, as
 * the image decoder does for covers. */
static void
emit(const AVFrame *frame, int max, double rotation, int grow)
{
	struct SwsContext *sws;
	uint8_t *bgra, *dst[4] = {0};
	int stride[4] = {0}, w = frame->width, h = frame->height, turns;
	int fw, fh;

	/* The display matrix's angle is clockwise-negative; ffmpeg's autorotate
	 * turns the picture upright by its opposite. */
	turns = (int)lround(-rotation / 90);
	fw = (turns % 2) ? h : w;
	fh = (turns % 2) ? w : h;
	/* force_original_aspect_ratio=decrease: shrink or grow to fit. */
	if (!grow && fw <= max && fh <= max)
		;
	else if ((double)fw / max > (double)fh / max) {
		fh = (int)fmax(1, (double)fh * max / fw);
		fw = max;
	} else {
		fw = (int)fmax(1, (double)fw * max / fh);
		fh = max;
	}
	w = (turns % 2) ? fh : fw;
	h = (turns % 2) ? fw : fh;
	if (!(bgra = malloc((size_t)w * h * 4)))
		die("out of memory");
	sws = scaler(frame, w, h, AV_PIX_FMT_BGRA);
	dst[0] = bgra;
	stride[0] = w * 4;
	sws_scale(sws, (const uint8_t *const *)frame->data, frame->linesize, 0,
	    frame->height, dst, stride);
	sws_freeContext(sws);
	bgra = rotate(bgra, &w, &h, -turns);
	printf("mak4-thumbnail %d %d\n", w, h);
	fwrite(bgra, 4, (size_t)w * h, stdout);
	free(bgra);
}

static double
rotation_of(const AVStream *st)
{
	const AVPacketSideData *sd;

	sd = av_packet_side_data_get(st->codecpar->coded_side_data,
	    st->codecpar->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX);
	return sd && sd->size >= 9 * 4 ?
	    av_display_rotation_get((const int32_t *)sd->data) : 0;
}

/* Preserve ImageIO's orientation and colour handling for embedded artwork. */
static int
cover_image(const AVPacket *packet, int max)
{
	const void *keys[] = {kCGImageSourceCreateThumbnailFromImageAlways,
	    kCGImageSourceThumbnailMaxPixelSize,
	    kCGImageSourceCreateThumbnailWithTransform};
	const void *values[] = {kCFBooleanTrue, NULL, kCFBooleanTrue};
	CFDataRef data;
	CFNumberRef size;
	CFDictionaryRef options;
	CGImageSourceRef source;
	CGImageRef image;
	CGColorSpaceRef space;
	CGContextRef context;
	size_t w, h;

	data = CFDataCreate(NULL, packet->data, packet->size);
	source = data ? CGImageSourceCreateWithData(data, NULL) : NULL;
	if (data)
		CFRelease(data);
	if (!source)
		return 0;
	size = CFNumberCreate(NULL, kCFNumberIntType, &max);
	values[1] = size;
	options = CFDictionaryCreate(NULL, keys, values, 3,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	image = CGImageSourceCreateThumbnailAtIndex(source, 0, options);
	CFRelease(options);
	CFRelease(size);
	CFRelease(source);
	if (!image)
		return 0;
	w = CGImageGetWidth(image);
	h = CGImageGetHeight(image);
	space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	context = CGBitmapContextCreate(NULL, w, h, 8, w * 4, space,
	    kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
	CGColorSpaceRelease(space);
	if (!context)
		die("cannot allocate cover image");
	CGContextDrawImage(context, CGRectMake(0, 0, w, h), image);
	CGImageRelease(image);
	printf("mak4-thumbnail %zu %zu\n", w, h);
	fwrite(CGBitmapContextGetData(context), 4, w * h, stdout);
	CGContextRelease(context);
	return 1;
}

int
main(int argc, char *argv[])
{
	AVFormatContext *fmt = NULL;
	AVCodecContext *dec;
	const AVCodec *codec;
	AVStream *st;
	Candidate c[CANDIDATES];
	int cover = 0, max, s, n, i, pass;
	int64_t at = 0;
	AVDictionaryEntry *role;

	av_log_set_level(AV_LOG_QUIET);
	if (argc > 1 && !strcmp(argv[1], "-c")) {
		cover = 1;
		argv++;
		argc--;
	}
	if (argc != 3 || (max = atoi(argv[2])) <= 0 || max > MAXSIDE) {
		fputs("usage: mak4-thumbnail [-c] file maxpixels\n", stderr);
		return 2;
	}
	if (avformat_open_input(&fmt, argv[1], NULL, NULL) < 0 ||
	    avformat_find_stream_info(fmt, NULL) < 0)
		die("cannot read media");
	s = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
	if (s < 0)
		die("no picture");
	st = fmt->streams[s];
	if (cover) {
		/* Prefer the FLAC/ID3 front cover, then the first picture. */
		s = -1;
		for (i = 0; i < (int)fmt->nb_streams; i++) {
			st = fmt->streams[i];
			if (st->codecpar->codec_type != AVMEDIA_TYPE_VIDEO)
				continue;
			if (s < 0)
				s = i;
			role = av_dict_get(st->metadata, "comment", NULL, 0);
			if (role &&
			    !av_strcasecmp(role->value, "Cover (front)")) {
				s = i;
				break;
			}
		}
		st = fmt->streams[s];
		codec = avcodec_find_decoder(st->codecpar->codec_id);
	}
	if (cover && (st->disposition & AV_DISPOSITION_ATTACHED_PIC) &&
	    cover_image(&st->attached_pic, max)) {
		avformat_close_input(&fmt);
		return fflush(stdout) ? 1 : 0;
	}
	if (!codec || st->codecpar->width <= 0 || st->codecpar->height <= 0 ||
	    st->codecpar->width > MAXSIDE || st->codecpar->height > MAXSIDE)
		die("unsupported picture");
	if (!cover && fmt->duration > 0)
		at = fmt->duration / 5;
	for (pass = 0; pass < 2; pass++) {
		if (!(dec = avcodec_alloc_context3(codec)) ||
		    avcodec_parameters_to_context(dec, st->codecpar) < 0 ||
		    avcodec_open2(dec, codec, NULL) < 0)
			die("cannot open decoder");
		if (cover && st->disposition & AV_DISPOSITION_ATTACHED_PIC) {
			avcodec_send_packet(dec, &st->attached_pic);
			avcodec_send_packet(dec, NULL);
		}
		if (!cover && pass == 0 && at > 0)
			av_seek_frame(fmt, -1, at, AVSEEK_FLAG_BACKWARD);
		else if (!cover)
			av_seek_frame(fmt, -1, 0, AVSEEK_FLAG_BACKWARD);
		n = decode(fmt, dec, s, c, cover ? 1 : CANDIDATES,
		    !cover && pass == 0 && at > 0 ? av_rescale_q(at,
		    AV_TIME_BASE_Q, st->time_base) + (st->start_time ==
		    AV_NOPTS_VALUE ? 0 : st->start_time) : INT64_MIN);
		avcodec_free_context(&dec);
		if (n > 0) {
			emit(c[cover ? 0 : representative(c, n)].frame, max,
			    cover ? 0 : rotation_of(st), !cover);
			for (i = 0; i < n; i++)
				av_frame_free(&c[i].frame);
			avformat_close_input(&fmt);
			return fflush(stdout) ? 1 : 0;
		}
		if (cover || at <= 0)
			break;
	}
	avformat_close_input(&fmt);
	die("no frame");
	return 1;
}
