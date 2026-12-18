/* mkd-thumbnail [-c] file maxpixels: video frame or cover as BGRA. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avstring.h>
#include <libavutil/display.h>
#include <libswscale/swscale.h>
#define NC 20
#define MX 16384
#define W(c, x) ((c) ? (void)(x) : (void)0)
#define I(c, ...)            \
        if (c) {             \
                __VA_ARGS__; \
        }
#define LP(i, n, ...)                     \
        for ((i) = 0; (i) < (n); (i)++) { \
                __VA_ARGS__;              \
        }
#define BGRA (kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little)
struct cand {
	uint8_t *px;
	int w, h, hi[768];
};
struct sws_cache {
	struct SwsContext *ctx;
	enum AVColorSpace cs;
	enum AVColorRange cr;
};
static int
cover_pic(const AVPacket *pkt, int max)
{
	const void *k[3] = { kCGImageSourceCreateThumbnailFromImageAlways,
	                     kCGImageSourceThumbnailMaxPixelSize,
	                     kCGImageSourceCreateThumbnailWithTransform };
	const void *v[3] = { kCFBooleanTrue, 0, kCFBooleanTrue };
	CFDataRef d = CFDataCreate(0, pkt->data, pkt->size);
	CGImageSourceRef s = d ? CGImageSourceCreateWithData(d, 0) : 0;
	CFTypeRef sz, o;
	CGImageRef g;
	CGColorSpaceRef cs;
	CGContextRef cx;
	size_t w, h;
	W(d, CFRelease(d));
	I(!s, return 0);
	v[1] = sz = CFNumberCreate(0, kCFNumberIntType, &max);
	o = CFDictionaryCreate(0, k, v, 3, &kCFTypeDictionaryKeyCallBacks,
	                       &kCFTypeDictionaryValueCallBacks);
	g = CGImageSourceCreateThumbnailAtIndex(s, 0, o);
	CFRelease(o);
	CFRelease(sz);
	CFRelease(s);
	I(!g, return 0);
	w = CGImageGetWidth(g);
	h = CGImageGetHeight(g);
	if (w == 0 || h == 0 || w > MX || h > MX) {
		CGImageRelease(g);
		return 0;
	}
	cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	cx = CGBitmapContextCreate(0, w, h, 8, w * 4, cs, BGRA);
	CGColorSpaceRelease(cs);
	W(!cx, (fprintf(stderr, "mkd-thumbnail: %s\n",
	                "cannot allocate cover image"),
	        exit(1)));
	CGContextDrawImage(cx, CGRectMake(0, 0, (double)w, (double)h), g);
	printf("mkd-thumbnail %zu %zu\n", w, h);
	fwrite(CGBitmapContextGetData(cx), 4, w * h, stdout);
	CGImageRelease(g);
	CGContextRelease(cx);
	return 1;
}
static int
add_cand(const AVFrame *f, int max, int grow, struct cand *o,
         struct sws_cache *sc)
{
	struct SwsContext *s, *prev;
	const int *t, *iv;
	int fw = f->width, fh = f->height, m, *hi = o->hi;
	int w, h, sr, dr, br, co, sa, st[4] = { 0 }, ok;
	uint8_t *b, *d[4] = { 0 };
	size_t i, n;
	if (fw <= 0 || fh <= 0 || fw > MX || fh > MX)
		return 0;
	m = fw > fh ? fw : fh;
	if (grow || m > max) {
		if (fw >= fh) {
			w = max;
			h = (int)fmax(1, lround((double)fh * max / fw));
		} else {
			h = max;
			w = (int)fmax(1, lround((double)fw * max / fh));
		}
	} else {
		w = fw;
		h = fh;
	}
	st[0] = w * 4;
	n = (size_t)w * h;
	W(!(b = malloc(n * 4)),
	  (fprintf(stderr, "mkd-thumbnail: %s\n", "out of memory"), exit(1)));
	d[0] = b;
	if (sc->ctx && f->colorspace == AVCOL_SPC_UNSPECIFIED &&
	    sc->cs != AVCOL_SPC_UNSPECIFIED) {
		sws_freeContext(sc->ctx);
		sc->ctx = 0;
		sc->cs = AVCOL_SPC_UNSPECIFIED;
		sc->cr = AVCOL_RANGE_UNSPECIFIED;
	}
	prev = sc->ctx;
	s = sws_getCachedContext(prev, fw, fh, f->format, w, h,
	                         AV_PIX_FMT_BGRA, SWS_BICUBIC, 0, 0, 0);
	W(!s,
	  (fprintf(stderr, "mkd-thumbnail: %s\n", "unsupported pixel format"),
	   exit(1)));
	sc->ctx = s;
	if (s != prev || f->colorspace != sc->cs || f->color_range != sc->cr) {
		ok = f->colorspace != AVCOL_SPC_UNSPECIFIED &&
		     !sws_getColorspaceDetails(s, (int **)&iv, &sr, (int **)&t,
		                               &dr, &br, &co, &sa);
		if (ok) {
			if (f->color_range != AVCOL_RANGE_UNSPECIFIED)
				sr = f->color_range == AVCOL_RANGE_JPEG;
			sws_setColorspaceDetails(
				s, sws_getCoefficients(f->colorspace), sr, t,
				dr, br, co, sa);
		}
		sc->cs = f->colorspace;
		sc->cr = f->color_range;
	}
	sws_scale(s, (const uint8_t *const *)f->data, f->linesize, 0, fh, d,
	          st);
	o->px = b;
	o->w = w;
	o->h = h;
	memset(hi, 0, 3072);
	for (i = 0; i < n * 4; i += 4) {
		hi[b[i]]++;
		hi[256 + b[i + 1]]++;
		hi[512 + b[i + 2]]++;
	}
	return 1;
}
int
main(int ac, char *av[])
{
	AVFormatContext *fm = 0;
	AVCodecContext *d;
	const AVCodec *cd;
	const AVPacketSideData *sd;
	AVStream *st;
	AVCodecParameters *cp;
	AVPacket *q;
	AVFrame *f;
	AVDictionaryEntry *r;
	struct cand c[NC];
	struct sws_cache sws = { 0, AVCOL_SPC_UNSPECIFIED,
		                 AVCOL_RANGE_UNSPECIFIED };
	double hm[768] = { 0 }, e, best = HUGE_VAL, dv;
	uint32_t *a, *b;
	int v = 0, m, s = -1, n = 0, i, j, p, eof, att, tr = 0, k, pk = 0;
	int w, h, nw, nh, x, y;
	int64_t at = 0, from, ts;
	av_log_set_level(AV_LOG_QUIET);
	W(ac > 1 && !strcmp(av[1], "-c"), (v = 1, av++, ac--));
	if (ac != 3 || (m = atoi(av[2])) <= 0 || m > MX) {
		fputs("usage: mkd-thumbnail [-c] file maxpixels\n", stderr);
		return 2;
	}
	W(avformat_open_input(&fm, av[1], 0, 0) < 0 ||
	          avformat_find_stream_info(fm, 0) < 0,
	  (fprintf(stderr, "mkd-thumbnail: %s\n", "cannot read media"),
	   exit(1)));
	if (!v)
		s = av_find_best_stream(fm, AVMEDIA_TYPE_VIDEO, -1, -1, &cd,
		                        0);
	else {
		for (i = 0; i < (int)fm->nb_streams; i++) {
			st = fm->streams[i];
			I(st->codecpar->codec_type != AVMEDIA_TYPE_VIDEO,
			  continue);
			W(s < 0, s = i);
			r = av_dict_get(st->metadata, "comment", 0, 0);
			W(r && !av_strcasecmp(r->value, "Cover (front)"),
			  (s = i, i = (int)fm->nb_streams));
		}
		cd = s < 0 ? 0 :
		             avcodec_find_decoder(
				     fm->streams[s]->codecpar->codec_id);
	}
	W(s < 0,
	  (fprintf(stderr, "mkd-thumbnail: %s\n", "no picture"), exit(1)));
	st = fm->streams[s];
	cp = st->codecpar;
	att = v && (st->disposition & AV_DISPOSITION_ATTACHED_PIC);
	I(att && cover_pic(&st->attached_pic, m), goto done);
	W(!cd || cp->width <= 0 || cp->height <= 0 || cp->width > MX ||
	          cp->height > MX,
	  (fprintf(stderr, "mkd-thumbnail: %s\n", "unsupported picture"),
	   exit(1)));
	if (!v) {
		at = fm->duration > 0 ? fm->duration / 5 : 0;
		sd = av_packet_side_data_get(cp->coded_side_data,
		                             cp->nb_coded_side_data,
		                             AV_PKT_DATA_DISPLAYMATRIX);
		W(sd && sd->size >= 36,
		  tr = (int)lround(
			  -av_display_rotation_get((const int32_t *)sd->data) /
			  90));
	}
	for (p = 0; p < 2; p++) {
		d = avcodec_alloc_context3(cd);
		from = INT64_MIN;
		W(!d || avcodec_parameters_to_context(d, cp) < 0 ||
		          avcodec_open2(d, cd, 0) < 0,
		  (fprintf(stderr, "mkd-thumbnail: %s\n",
		           "cannot open decoder"),
		   exit(1)));
		if (att) {
			avcodec_send_packet(d, &st->attached_pic);
			avcodec_send_packet(d, 0);
		} else if (!v) {
			av_seek_frame(fm, -1, !p && at > 0 ? at : 0,
			              AVSEEK_FLAG_BACKWARD);
			if (!p && at > 0)
				from = av_rescale_q(at, AV_TIME_BASE_Q,
				                    st->time_base) +
				       (st->start_time == AV_NOPTS_VALUE ?
				                0 :
				                st->start_time);
		}
		q = av_packet_alloc();
		f = av_frame_alloc();
		W(!q || !f,
		  (fprintf(stderr, "mkd-thumbnail: %s\n", "out of memory"),
		   exit(1)));
		for (n = eof = 0; n < (v ? 1 : NC);) {
			if (!avcodec_receive_frame(d, f)) {
				ts = f->best_effort_timestamp;
				if ((ts == AV_NOPTS_VALUE || ts >= from) &&
				    add_cand(f, m, !v, &c[n], &sws))
					n++;
				av_frame_unref(f);
			} else if (eof)
				break;
			else if (av_read_frame(fm, q) < 0) {
				eof = 1;
				avcodec_send_packet(d, 0);
			} else {
				W(q->stream_index == s,
				  avcodec_send_packet(d, q));
				av_packet_unref(q);
			}
		}
		av_frame_free(&f);
		av_packet_free(&q);
		avcodec_free_context(&d);
		I(n > 0 || v || at <= 0, break);
	}
	sws_freeContext(sws.ctx);
	W(!n, (fprintf(stderr, "mkd-thumbnail: %s\n", "no frame"), exit(1)));
	LP(i, v ? 0 : n, LP(j, 768, hm[j] += c[i].hi[j]));
	LP(i, v ? 0 : n, e = 0;
	   LP(j, 768, dv = c[i].hi[j] - hm[j] / n; e += dv * dv);
	   W(e < best, (best = e, pk = i)));
	a = (uint32_t *)c[pk].px;
	w = c[pk].w;
	h = c[pk].h;
	c[pk].px = 0;
	if ((k = ((-tr % 4) + 4) % 4)) {
		nw = k % 2 ? h : w, nh = k % 2 ? w : h;
		W(!(b = malloc((size_t)nw * nh * 4)),
		  (fprintf(stderr, "mkd-thumbnail: %s\n", "out of memory"),
		   exit(1)));
		LP(i, w * h, x = i % w; y = i / w;
		   j = k == 1 ? (w - 1 - x) * h + y : x * h + h - 1 - y;
		   b[k == 2 ? w * h - 1 - i : j] = a[i]);
		free(a);
		a = b;
		w = nw;
		h = nh;
	}
	printf("mkd-thumbnail %d %d\n", w, h);
	fwrite(a, 4, (size_t)w * h, stdout);
	free(a);
	LP(i, n, free(c[i].px));
done:
	return avformat_close_input(&fm), fflush(stdout) ? 1 : 0;
}
