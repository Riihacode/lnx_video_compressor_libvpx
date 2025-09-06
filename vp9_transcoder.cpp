// vp9_transcoder.cpp
// Minimal VP9 transcoder using FFmpeg API (7+/8+) and libvpx-vp9.
// - Decodes input video (any codec supported by your FFmpeg build)
// - Re-encodes video to VP9 (libvpx-vp9)
// - Copies audio stream (if present) without re-encoding into Matroska (MKV)
//
// Build deps on Arch/CachyOS:
//   sudo pacman -S ffmpeg libvpx pkgconf base-devel cmake ninja
//
// Compile (via CMakeLists.txt provided):
//   mkdir -p build && cd build && cmake -G Ninja .. && ninja
// Run:
//   ./vp9_transcoder input.mp4 output.mkv --crf 30 --preset 4 --threads 4 --row-mt 1

// [WORK] ====================================
// #include <iostream>
// #include <string>
// #include <vector>
// #include <stdexcept>
// #include <cstring>
// #include <chrono>
// #include <algorithm>

// extern "C" {
//     #include <libavformat/avformat.h>
//     #include <libavcodec/avcodec.h>
//     #include <libswscale/swscale.h>
//     #include <libavutil/imgutils.h>
//     #include <libavutil/opt.h>
// }

// struct Options {
//     std::string in_path;
//     std::string out_path;
//     int crf = 30;            // 4..63 (VP9). Lower = better quality.
//     int preset = 4;          // maps to libvpx "cpu-used" inverted sense (we'll map below)
//     int threads = 0;         // 0 = auto
//     int row_mt = 1;          // row-based multi-threading for VP9
// };

// static void check(int rc, const char* msg) {
//     if (rc < 0) {
//         char err[256];
//         av_strerror(rc, err, sizeof(err));
//         throw std::runtime_error(std::string(msg) + ": " + err);
//     }
// }

// static AVRational make_q(int num, int den){ AVRational q; q.num=num; q.den=den; return q; }

// int main(int argc, char** argv) {
//     av_log_set_level(AV_LOG_INFO);

//     if (argc < 3) {
//         std::cerr << "Usage: " << argv[0] << " <input> <output.mkv> [--crf N] [--preset 0-8] [--threads N] [--row-mt 0|1]\n";
//         return 1;
//     }

//     Options opt;
//     opt.in_path = argv[1];
//     opt.out_path = argv[2];
//     for (int i=3; i<argc; ++i) {
//         if (!strcmp(argv[i], "--crf") && i+1<argc) opt.crf = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--preset") && i+1<argc) opt.preset = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--threads") && i+1<argc) opt.threads = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--row-mt") && i+1<argc) opt.row_mt = std::stoi(argv[++i]);
//     }

//     AVFormatContext* ifmt = nullptr;
//     check(avformat_open_input(&ifmt, opt.in_path.c_str(), nullptr, nullptr), "open input");
//     check(avformat_find_stream_info(ifmt, nullptr), "find stream info");

//     int v_idx = av_find_best_stream(ifmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
//     if (v_idx < 0) throw std::runtime_error("No video stream");

//     int a_idx = av_find_best_stream(ifmt, AVMEDIA_TYPE_AUDIO, -1, v_idx, nullptr, 0);
//     // a_idx can be <0 meaning no audio present

//     AVStream* in_vst = ifmt->streams[v_idx];
//     const AVCodec* vdec = avcodec_find_decoder(in_vst->codecpar->codec_id);
//     if (!vdec) throw std::runtime_error("Decoder not found");

//     AVCodecContext* vdec_ctx = avcodec_alloc_context3(vdec);
//     if (!vdec_ctx) throw std::runtime_error("alloc vdec ctx failed");
//     check(avcodec_parameters_to_context(vdec_ctx, in_vst->codecpar), "copy dec params");
//     check(avcodec_open2(vdec_ctx, vdec, nullptr), "open decoder");

//     // [DURATION] Durasi input (detik) untuk progress (0 jika unknown / live)
//     const double in_dur =  (ifmt->duration > 0) ? (ifmt->duration / (double)AV_TIME_BASE) : 0.0;

//     // Output context (ditentukan sistem)
//     AVFormatContext* ofmt = nullptr;
//     check(avformat_alloc_output_context2(&ofmt, nullptr, nullptr, opt.out_path.c_str()), "alloc output");   // Biar ga harus mkv

//     // Video encoder: libvpx-vp9
//     const AVCodec* venc = avcodec_find_encoder_by_name("libvpx-vp9");
//     if (!venc) throw std::runtime_error("libvpx-vp9 encoder not found. Ensure FFmpeg built with --enable-libvpx.");

//     AVStream* out_vst = avformat_new_stream(ofmt, nullptr);
//     if (!out_vst) throw std::runtime_error("new video stream failed");

//     AVCodecContext* venc_ctx = avcodec_alloc_context3(venc);
//     if (!venc_ctx) throw std::runtime_error("alloc venc ctx failed");

//     // Basic encoding params
//     venc_ctx->width  = vdec_ctx->width;
//     venc_ctx->height = vdec_ctx->height;
//     venc_ctx->pix_fmt = AV_PIX_FMT_YUV420P; // VP9 expects 4:2:0 by default

//     // Try to preserve nominal framerate/time_base
//     AVRational src_tb = in_vst->time_base.num && in_vst->time_base.den ? in_vst->time_base : make_q(1, 1000);
//     AVRational src_fr = in_vst->avg_frame_rate.num && in_vst->avg_frame_rate.den ? in_vst->avg_frame_rate : av_guess_frame_rate(ifmt, in_vst, nullptr);
//     if (!src_fr.num || !src_fr.den) src_fr = make_q(25,1);
//     venc_ctx->time_base = av_inv_q(src_fr); // common practice for encoders

//     // Rate control: CRF mode
//     // libvpx CRF uses -crf + -b:v 0
//     AVDictionary* enc_opts = nullptr;
//     av_dict_set(&enc_opts, "b", "0", 0); // b:v 0 (constant quality)

//     char crf_str[16]; snprintf(crf_str, sizeof(crf_str), "%d", opt.crf);
//     av_dict_set(&enc_opts, "crf", crf_str, 0);

//     // Map preset (user-friendly 0..8) to libvpx cpu-used (0=best quality/slow .. 8=fast)
//     char cpu_used[8]; snprintf(cpu_used, sizeof(cpu_used), "%d", std::min(std::max(opt.preset,0),8));
//     av_dict_set(&enc_opts, "cpu-used", cpu_used, 0);

//     if (opt.row_mt) av_dict_set(&enc_opts, "row-mt", "1", 0);
//     if (opt.threads > 0) {
//         char th[8]; snprintf(th, sizeof(th), "%d", opt.threads);
//         av_dict_set(&enc_opts, "threads", th, 0);
//     }

//     // Some compatibility flags
//     av_opt_set(venc_ctx->priv_data, "lag-in-frames", "0", 0); // reduce latency

//     // Global header if required by container
//     if (ofmt->oformat->flags & AVFMT_GLOBALHEADER) venc_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

//     check(avcodec_open2(venc_ctx, venc, &enc_opts), "open encoder");
//     av_dict_free(&enc_opts);

//     // Tie codecpar to stream
//     check(avcodec_parameters_from_context(out_vst->codecpar, venc_ctx), "copy enc params to out stream");
//     out_vst->time_base = venc_ctx->time_base;

//     // Optional audio stream copy
//     AVStream* out_ast = nullptr;
//     AVStream* in_ast = nullptr;
//     if (a_idx >= 0) {
//         in_ast = ifmt->streams[a_idx];
//         out_ast = avformat_new_stream(ofmt, nullptr);
//         if (!out_ast) throw std::runtime_error("new audio stream failed");
//         check(avcodec_parameters_copy(out_ast->codecpar, in_ast->codecpar), "copy audio params");
//         out_ast->codecpar->codec_tag = 0; // Matroska ignores tags
//         // keep source time_base for packet rescaling later
//         out_ast->time_base = in_ast->time_base.num && in_ast->time_base.den ? in_ast->time_base : make_q(1, 48000);
//     }

//     // Open IO and write header
//     if (!(ofmt->oformat->flags & AVFMT_NOFILE)) {
//         check(avio_open(&ofmt->pb, opt.out_path.c_str(), AVIO_FLAG_WRITE), "avio_open");
//     }
//     check(avformat_write_header(ofmt, nullptr), "write header");

//     // Scaling if needed
//     SwsContext* sws = nullptr;
//     AVFrame* sws_frame = nullptr;

//     auto alloc_frame = [](int w, int h, AVPixelFormat fmt){
//         AVFrame* f = av_frame_alloc();
//         f->format = fmt; f->width=w; f->height=h;
//         if (av_frame_get_buffer(f, 32) < 0) return (AVFrame*)nullptr;
//         return f;
//     };

//     AVPacket* ipkt = av_packet_alloc();
//     AVFrame*  vfrm = av_frame_alloc();
//     AVPacket* opkt = av_packet_alloc();

//     int64_t v_pts = 0; // encoder pts counter if needed

//     // Main loop
//     while (av_read_frame(ifmt, ipkt) >= 0) {
//         if (ipkt->stream_index == v_idx) {
//             // send to decoder
//             check(avcodec_send_packet(vdec_ctx, ipkt), "send pkt to decoder");
//             av_packet_unref(ipkt);

//             while (true) {
//                 int rr = avcodec_receive_frame(vdec_ctx, vfrm);
//                 if (rr == AVERROR(EAGAIN) || rr == AVERROR_EOF) break;
//                 check(rr, "receive frame");

//                 // Convert to YUV420P if needed
//                 if (vfrm->format != AV_PIX_FMT_YUV420P) {
//                     if (!sws) {
//                         sws = sws_getContext(vdec_ctx->width, vdec_ctx->height, (AVPixelFormat)vfrm->format,
//                                              venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P,
//                                              SWS_BILINEAR, nullptr, nullptr, nullptr);
//                         if (!sws) throw std::runtime_error("sws_getContext failed");
//                         sws_frame = alloc_frame(venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P);
//                         if (!sws_frame) throw std::runtime_error("alloc sws_frame failed");
//                     }
//                     check(sws_scale_frame(sws, sws_frame, vfrm), "sws_scale_frame");
//                     sws_frame->pts = av_rescale_q(vfrm->best_effort_timestamp, in_vst->time_base, venc_ctx->time_base);

//                     check(avcodec_send_frame(venc_ctx, sws_frame), "send frame to encoder");
//                 } else {
//                     // Use original frame
//                     AVFrame* enc_in = vfrm;
//                     enc_in->pts = av_rescale_q(vfrm->best_effort_timestamp, in_vst->time_base, venc_ctx->time_base);
//                     check(avcodec_send_frame(venc_ctx, enc_in), "send frame to encoder");
//                 }

//                 while (true) {
//                     int er = avcodec_receive_packet(venc_ctx, opkt);
//                     if (er == AVERROR(EAGAIN) || er == AVERROR_EOF) break;
//                     check(er, "receive enc pkt");

//                     // Rescale to stream time_base and write
//                     av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//                     opkt->stream_index = out_vst->index;
//                     check(av_interleaved_write_frame(ofmt, opkt), "write video packet");
//                     av_packet_unref(opkt);
//                 }
//                 av_frame_unref(vfrm);
//             }
//         } else if (a_idx >= 0 && ipkt->stream_index == a_idx && out_ast) {
//             // Direct stream copy for audio
//             av_packet_rescale_ts(ipkt, in_ast->time_base, out_ast->time_base);
//             ipkt->stream_index = out_ast->index;
//             check(av_interleaved_write_frame(ofmt, ipkt), "write audio packet");
//             av_packet_unref(ipkt);
//         } else {
//             av_packet_unref(ipkt);
//         }
//     }

//     // Flush decoder
//     check(avcodec_send_packet(vdec_ctx, nullptr), "send flush to decoder");
//     while (true) {
//         int rr = avcodec_receive_frame(vdec_ctx, vfrm);
//         if (rr == AVERROR_EOF || rr == AVERROR(EAGAIN)) break;
//         check(rr, "receive frame (flush)");
//         // Convert/encode same as above (rarely needed if decoder had leftover)
//         AVFrame* enc_in = vfrm;
//         if (vfrm->format != AV_PIX_FMT_YUV420P) {
//             if (!sws) {
//                 sws = sws_getContext(vdec_ctx->width, vdec_ctx->height, (AVPixelFormat)vfrm->format,
//                                      venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P,
//                                      SWS_BILINEAR, nullptr, nullptr, nullptr);
//                 if (!sws) throw std::runtime_error("sws_getContext failed (flush)");
//                 sws_frame = alloc_frame(venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P);
//                 if (!sws_frame) throw std::runtime_error("alloc sws_frame failed (flush)");
//             }
//             check(sws_scale_frame(sws, sws_frame, vfrm), "sws_scale_frame (flush)");
//             sws_frame->pts = av_rescale_q(vfrm->best_effort_timestamp, in_vst->time_base, venc_ctx->time_base);
//             enc_in = sws_frame;
//         } else {
//             vfrm->pts = av_rescale_q(vfrm->best_effort_timestamp, in_vst->time_base, venc_ctx->time_base);
//         }
//         check(avcodec_send_frame(venc_ctx, enc_in), "send frame (flush)");
//         while (true) {
//             int er = avcodec_receive_packet(venc_ctx, opkt);
//             if (er == AVERROR(EAGAIN) || er == AVERROR_EOF) break;
//             check(er, "receive enc pkt (flush)");
//             av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//             opkt->stream_index = out_vst->index;
//             check(av_interleaved_write_frame(ofmt, opkt), "write video packet (flush)");
//             av_packet_unref(opkt);
//         }
//         av_frame_unref(vfrm);
//     }

//     // Flush encoder
//     check(avcodec_send_frame(venc_ctx, nullptr), "send null frame to encoder");
//     while (true) {
//         int er = avcodec_receive_packet(venc_ctx, opkt);
//         if (er == AVERROR_EOF || er == AVERROR(EAGAIN)) break;
//         check(er, "receive enc pkt (final)");
//         av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//         opkt->stream_index = out_vst->index;
//         check(av_interleaved_write_frame(ofmt, opkt), "write final video packet");
//         av_packet_unref(opkt);
//     }

//     check(av_write_trailer(ofmt), "write trailer");

//     if (!(ofmt->oformat->flags & AVFMT_NOFILE) && ofmt->pb) avio_closep(&ofmt->pb);

//     if (sws_frame) av_frame_free(&sws_frame);
//     if (sws) sws_freeContext(sws);
//     av_packet_free(&opkt);
//     av_frame_free(&vfrm);
//     av_packet_free(&ipkt);

//     avcodec_free_context(&venc_ctx);
//     avcodec_free_context(&vdec_ctx);

//     avformat_free_context(ofmt);
//     avformat_close_input(&ifmt);

//     std::cout << "Done: " << opt.out_path << "\n";
//     return 0;
// }

// vp9_transcoder.cpp  — FFmpeg + libvpx-vp9 with realtime progress
// Build (Arch/CachyOS):
//   g++ vp9_transcoder.cpp -o vp9_transcoder \
//      $(pkg-config --cflags --libs libavformat libavcodec libavutil libswscale) \
//      -std=c++17 -fexceptions -frtti
//
// Run:
//   ./vp9_transcoder input.mp4 out_vp9_1080p.mkv --crf 30 --preset 4 --threads 8 --row-mt 1

// #include <iostream>
// #include <string>
// #include <vector>
// #include <stdexcept>
// #include <cstring>
// #include <chrono>   // <-- progress timing
// #include <algorithm>
// #include <cinttypes>
// static inline double safe_div(double a, double b) { return (b > 1e-9) ? (a/b) : 0.0; }

// extern "C" {
// #include <libavformat/avformat.h>
// #include <libavcodec/avcodec.h>
// #include <libswscale/swscale.h>
// #include <libavutil/imgutils.h>
// #include <libavutil/opt.h>
// }

// struct Options {
//     std::string in_path;
//     std::string out_path;
//     int crf = 30;            // 4..63 (VP9). Lower = better quality.
//     int preset = 4;          // maps to libvpx cpu-used (0 slow/bagus .. 8 cepat)
//     int threads = 0;         // 0 = auto
//     int row_mt = 1;          // row-based multi-threading for VP9
// };

// static void check(int rc, const char* msg) {
//     if (rc < 0) {
//         char err[256];
//         av_strerror(rc, err, sizeof(err));
//         throw std::runtime_error(std::string(msg) + ": " + err);
//     }
// }

// static AVRational make_q(int num, int den){ AVRational q; q.num=num; q.den=den; return q; }

// int main(int argc, char** argv) {
//     av_log_set_level(AV_LOG_INFO);

//     if (argc < 3) {
//         std::cerr << "Usage: " << argv[0] << " <input> <output.{mkv|mp4|webm}>"
//                   << " [--crf N] [--preset 0-8] [--threads N] [--row-mt 0|1]\n";
//         return 1;
//     }

//     Options opt;
//     opt.in_path = argv[1];
//     opt.out_path = argv[2];
//     for (int i=3; i<argc; ++i) {
//         if (!strcmp(argv[i], "--crf") && i+1<argc) opt.crf = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--preset") && i+1<argc) opt.preset = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--threads") && i+1<argc) opt.threads = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--row-mt") && i+1<argc) opt.row_mt = std::stoi(argv[++i]);
//     }

//     AVFormatContext* ifmt = nullptr;
//     check(avformat_open_input(&ifmt, opt.in_path.c_str(), nullptr, nullptr), "open input");
//     check(avformat_find_stream_info(ifmt, nullptr), "find stream info");

//     int v_idx = av_find_best_stream(ifmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
//     if (v_idx < 0) throw std::runtime_error("No video stream");

//     int a_idx = av_find_best_stream(ifmt, AVMEDIA_TYPE_AUDIO, -1, v_idx, nullptr, 0);
//     // a_idx bisa <0 (tanpa audio)

//     AVStream* in_vst = ifmt->streams[v_idx];
//     const AVCodec* vdec = avcodec_find_decoder(in_vst->codecpar->codec_id);
//     if (!vdec) throw std::runtime_error("Decoder not found");

//     AVCodecContext* vdec_ctx = avcodec_alloc_context3(vdec);
//     if (!vdec_ctx) throw std::runtime_error("alloc vdec ctx failed");
//     check(avcodec_parameters_to_context(vdec_ctx, in_vst->codecpar), "copy dec params");
//     check(avcodec_open2(vdec_ctx, vdec, nullptr), "open decoder");

//     // Durasi input (detik) untuk progress (0 jika unknown/live)
//     const double in_dur = (ifmt->duration > 0) ? (ifmt->duration / (double)AV_TIME_BASE) : 0.0;

//     // Output context: auto dari ekstensi
//     AVFormatContext* ofmt = nullptr;
//     check(avformat_alloc_output_context2(&ofmt, nullptr, nullptr, opt.out_path.c_str()), "alloc output");

//     // Video encoder: libvpx-vp9
//     const AVCodec* venc = avcodec_find_encoder_by_name("libvpx-vp9");
//     if (!venc) throw std::runtime_error("libvpx-vp9 encoder not found. Ensure FFmpeg built with --enable-libvpx.");

//     AVStream* out_vst = avformat_new_stream(ofmt, nullptr);
//     if (!out_vst) throw std::runtime_error("new video stream failed");

//     AVCodecContext* venc_ctx = avcodec_alloc_context3(venc);
//     if (!venc_ctx) throw std::runtime_error("alloc venc ctx failed");

//     // Basic encoding params
//     venc_ctx->width  = vdec_ctx->width;
//     venc_ctx->height = vdec_ctx->height;
//     venc_ctx->pix_fmt = AV_PIX_FMT_YUV420P; // VP9 default 4:2:0

//     // Framerate/time_base
//     AVRational src_fr = in_vst->avg_frame_rate.num && in_vst->avg_frame_rate.den
//                         ? in_vst->avg_frame_rate
//                         : av_guess_frame_rate(ifmt, in_vst, nullptr);
//     if (!src_fr.num || !src_fr.den) src_fr = make_q(25,1);
//     venc_ctx->time_base = av_inv_q(src_fr);

//     // Rate control: CRF mode
//     AVDictionary* enc_opts = nullptr;
//     av_dict_set(&enc_opts, "b", "0", 0); // b:v 0
//     char crf_str[16]; snprintf(crf_str, sizeof(crf_str), "%d", opt.crf);
//     av_dict_set(&enc_opts, "crf", crf_str, 0);
//     char cpu_used[8]; snprintf(cpu_used, sizeof(cpu_used), "%d", std::min(std::max(opt.preset,0),8));
//     av_dict_set(&enc_opts, "cpu-used", cpu_used, 0);
//     if (opt.row_mt) av_dict_set(&enc_opts, "row-mt", "1", 0);
//     if (opt.threads > 0) {
//         char th[8]; snprintf(th, sizeof(th), "%d", opt.threads);
//         av_dict_set(&enc_opts, "threads", th, 0);
//     }
//     av_opt_set(venc_ctx->priv_data, "lag-in-frames", "0", 0);

//     if (ofmt->oformat->flags & AVFMT_GLOBALHEADER) venc_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

//     check(avcodec_open2(venc_ctx, venc, &enc_opts), "open encoder");
//     av_dict_free(&enc_opts);

//     // Copy codecpar ke stream
//     check(avcodec_parameters_from_context(out_vst->codecpar, venc_ctx), "copy enc params to out stream");
//     out_vst->time_base = venc_ctx->time_base;

//     // Audio: stream copy (hati-hati jika output .webm tapi audio AAC → tidak WebM-valid)
//     AVStream* out_ast = nullptr;
//     AVStream* in_ast = nullptr;
//     if (a_idx >= 0) {
//         in_ast = ifmt->streams[a_idx];
//         out_ast = avformat_new_stream(ofmt, nullptr);
//         if (!out_ast) throw std::runtime_error("new audio stream failed");
//         check(avcodec_parameters_copy(out_ast->codecpar, in_ast->codecpar), "copy audio params");
//         out_ast->codecpar->codec_tag = 0;
//         out_ast->time_base = in_ast->time_base.num && in_ast->time_base.den ? in_ast->time_base : make_q(1, 48000);
//     }

//     // Open IO + header
//     if (!(ofmt->oformat->flags & AVFMT_NOFILE)) {
//         check(avio_open(&ofmt->pb, opt.out_path.c_str(), AVIO_FLAG_WRITE), "avio_open");
//     }
//     check(avformat_write_header(ofmt, nullptr), "write header");

//     // Scaling jika perlu
//     SwsContext* sws = nullptr;
//     AVFrame* sws_frame = nullptr;

//     auto alloc_frame = [](int w, int h, AVPixelFormat fmt){
//         AVFrame* f = av_frame_alloc();
//         f->format = fmt; f->width=w; f->height=h;
//         if (av_frame_get_buffer(f, 32) < 0) return (AVFrame*)nullptr;
//         return f;
//     };

//     AVPacket* ipkt = av_packet_alloc();
//     AVFrame*  vfrm = av_frame_alloc();
//     AVPacket* opkt = av_packet_alloc();

//     // ==== PROGRESS STATE ====
//     // auto t0 = std::chrono::steady_clock::now();
//     // auto t_last = t0;
//     // uint64_t out_bytes = 0;
//     // uint64_t enc_frames = 0;
//     // int64_t  last_pts_written = 0;

//     auto t0 = std::chrono::steady_clock::now();
//     auto t_last = t0;
//     uint64_t out_bytes = 0;
//     uint64_t enc_frames = 0;
//     int64_t  last_pts_written = 0;   // <- mulai dari 0, bukan sampah

//     // Main loop
//     while (av_read_frame(ifmt, ipkt) >= 0) {
//         if (ipkt->stream_index == v_idx) {
//             check(avcodec_send_packet(vdec_ctx, ipkt), "send pkt to decoder");
//             av_packet_unref(ipkt);

//             while (true) {
//                 int rr = avcodec_receive_frame(vdec_ctx, vfrm);
//                 if (rr == AVERROR(EAGAIN) || rr == AVERROR_EOF) break;
//                 check(rr, "receive frame");

//                 // Convert ke YUV420P bila perlu
//                 if (vfrm->format != AV_PIX_FMT_YUV420P) {
//                     if (!sws) {
//                         sws = sws_getContext(vdec_ctx->width, vdec_ctx->height, (AVPixelFormat)vfrm->format,
//                                              venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P,
//                                              SWS_BILINEAR, nullptr, nullptr, nullptr);
//                         if (!sws) throw std::runtime_error("sws_getContext failed");
//                         sws_frame = alloc_frame(venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P);
//                         if (!sws_frame) throw std::runtime_error("alloc sws_frame failed");
//                     }
//                     check(sws_scale_frame(sws, sws_frame, vfrm), "sws_scale_frame");
//                     sws_frame->pts = av_rescale_q(vfrm->best_effort_timestamp, in_vst->time_base, venc_ctx->time_base);
//                     check(avcodec_send_frame(venc_ctx, sws_frame), "send frame to encoder");
//                 } else {
//                     AVFrame* enc_in = vfrm;
//                     enc_in->pts = av_rescale_q(vfrm->best_effort_timestamp, in_vst->time_base, venc_ctx->time_base);
//                     check(avcodec_send_frame(venc_ctx, enc_in), "send frame to encoder");
//                 }

//                 while (true) {
//                     int er = avcodec_receive_packet(venc_ctx, opkt);
//                     if (er == AVERROR(EAGAIN) || er == AVERROR_EOF) break;
//                     check(er, "receive enc pkt");

//                     av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//                     opkt->stream_index = out_vst->index;
//                     check(av_interleaved_write_frame(ofmt, opkt), "write video packet");

//                     // ==== UPDATE PROGRESS ====
//                     out_bytes += opkt->size;
//                     enc_frames++;
//                     last_pts_written = opkt->pts;

//                     auto now = std::chrono::steady_clock::now();
//                     if (std::chrono::duration<double, std::milli>(now - t_last).count() > 500.0) {
//                         const double elapsed = std::chrono::duration<double>(now - t0).count();
//                         const double processed_sec = av_q2d(out_vst->time_base) * last_pts_written;
//                         const double speedX = (elapsed > 0.0) ? (processed_sec / elapsed) : 0.0;
//                         const double fps    = (elapsed > 0.0) ? (enc_frames  / elapsed) : 0.0;
//                         const double mbps   = (elapsed > 0.0) ? ((out_bytes / (1024.0*1024.0)) / elapsed) : 0.0;
//                         const double percent= (in_dur > 0.0) ? (processed_sec / in_dur * 100.0) : 0.0;
//                         const double eta    = (speedX > 0.0 && in_dur > 0.0) ? (in_dur - processed_sec) / speedX : 0.0;

//                         fprintf(stderr,
//                                 "\r[%.1f%%] %.1f fps | %.2fx | %.2f MB/s | out %.1f MB | ETA %.0fs   ",
//                                 percent, fps, speedX, mbps, out_bytes/(1024.0*1024.0), eta);
//                         fflush(stderr);
//                         t_last = now;
//                     }
//                     // ==========================

//                     av_packet_unref(opkt);
//                 }
//                 av_frame_unref(vfrm);
//             }
//         } else if (a_idx >= 0 && ipkt->stream_index == a_idx && out_ast) {
//             av_packet_rescale_ts(ipkt, in_ast->time_base, out_ast->time_base);
//             ipkt->stream_index = out_ast->index;
//             check(av_interleaved_write_frame(ofmt, ipkt), "write audio packet");
//             av_packet_unref(ipkt);
//         } else {
//             av_packet_unref(ipkt);
//         }
//     }

//     // Flush decoder
//     check(avcodec_send_packet(vdec_ctx, nullptr), "send flush to decoder");
//     while (true) {
//         int rr = avcodec_receive_frame(vdec_ctx, vfrm);
//         if (rr == AVERROR_EOF || rr == AVERROR(EAGAIN)) break;
//         check(rr, "receive frame (flush)");

//         AVFrame* enc_in = vfrm;
//         if (vfrm->format != AV_PIX_FMT_YUV420P) {
//             if (!sws) {
//                 sws = sws_getContext(vdec_ctx->width, vdec_ctx->height, (AVPixelFormat)vfrm->format,
//                                      venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P,
//                                      SWS_BILINEAR, nullptr, nullptr, nullptr);
//                 if (!sws) throw std::runtime_error("sws_getContext failed (flush)");
//                 sws_frame = alloc_frame(venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P);
//                 if (!sws_frame) throw std::runtime_error("alloc sws_frame failed (flush)");
//             }
//             check(sws_scale_frame(sws, sws_frame, vfrm), "sws_scale_frame (flush)");
//             sws_frame->pts = av_rescale_q(vfrm->best_effort_timestamp, in_vst->time_base, venc_ctx->time_base);
//             enc_in = sws_frame;
//         } else {
//             vfrm->pts = av_rescale_q(vfrm->best_effort_timestamp, in_vst->time_base, venc_ctx->time_base);
//         }
//         check(avcodec_send_frame(venc_ctx, enc_in), "send frame (flush)");
//         while (true) {
//             int er = avcodec_receive_packet(venc_ctx, opkt);
//             if (er == AVERROR(EAGAIN) || er == AVERROR_EOF) break;
//             check(er, "receive enc pkt (flush)");
//             av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//             opkt->stream_index = out_vst->index;
//             check(av_interleaved_write_frame(ofmt, opkt), "write video packet (flush)");

//             // progress update on flush
//             out_bytes += opkt->size;
//             enc_frames++;
//             last_pts_written = opkt->pts;

//             av_packet_unref(opkt);
//         }
//         av_frame_unref(vfrm);
//     }

//     // Flush encoder
//     check(avcodec_send_frame(venc_ctx, nullptr), "send null frame to encoder");
//     while (true) {
//         int er = avcodec_receive_packet(venc_ctx, opkt);
//         if (er == AVERROR_EOF || er == AVERROR(EAGAIN)) break;
//         check(er, "receive enc pkt (final)");
//         av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//         opkt->stream_index = out_vst->index;
//         check(av_interleaved_write_frame(ofmt, opkt), "write final video packet");

//         out_bytes += opkt->size;
//         enc_frames++;
//         last_pts_written = opkt->pts;

//         av_packet_unref(opkt);
//     }

//     check(av_write_trailer(ofmt), "write trailer");
//     fprintf(stderr, "\n"); // akhiri baris progress

//     if (!(ofmt->oformat->flags & AVFMT_NOFILE) && ofmt->pb) avio_closep(&ofmt->pb);

//     if (sws_frame) av_frame_free(&sws_frame);
//     if (sws) sws_freeContext(sws);
//     av_packet_free(&opkt);
//     av_frame_free(&vfrm);
//     av_packet_free(&ipkt);

//     avcodec_free_context(&venc_ctx);
//     avcodec_free_context(&vdec_ctx);

//     avformat_free_context(ofmt);
//     avformat_close_input(&ifmt);

//     std::cout << "Done: " << opt.out_path << "\n";
//     return 0;
// }

// vp9_transcoder.cpp — FFmpeg + libvpx-vp9 with realtime progress
// Run example:
//   ./vp9_transcoder input.mp4 out_vp9_1080p.mkv --crf 30 --preset 4 --threads 8 --row-mt 1

// #include <iostream>
// #include <string>
// #include <vector>
// #include <stdexcept>
// #include <cstring>
// #include <chrono>
// #include <algorithm>
// #include <cinttypes>

// extern "C" {
// #include <libavformat/avformat.h>
// #include <libavcodec/avcodec.h>
// #include <libswscale/swscale.h>
// #include <libavutil/imgutils.h>
// #include <libavutil/opt.h>
// }

// struct Options {
//     std::string in_path;
//     std::string out_path;
//     int crf = 30;     // 4..63 (VP9). Smaller = better quality
//     int preset = 4;   // maps to libvpx cpu-used (0 slow/better .. 8 fast)
//     int threads = 0;  // 0 = auto
//     int row_mt = 1;   // VP9 row-based multithreading
// };

// static inline double safe_div(double a, double b) { return (b > 1e-9) ? (a/b) : 0.0; }

// static void check(int rc, const char* msg) {
//     if (rc < 0) {
//         char err[256];
//         av_strerror(rc, err, sizeof(err));
//         throw std::runtime_error(std::string(msg) + ": " + err);
//     }
// }

// static AVRational make_q(int num, int den){ AVRational q{num, den}; return q; }

// int main(int argc, char** argv) {
//     av_log_set_level(AV_LOG_INFO);

//     if (argc < 3) {
//         std::cerr << "Usage: " << argv[0]
//                   << " <input> <output.{mkv|mp4|webm}>"
//                   << " [--crf N] [--preset 0-8] [--threads N] [--row-mt 0|1]\n";
//         return 1;
//     }

//     Options opt;
//     opt.in_path = argv[1];
//     opt.out_path = argv[2];
//     for (int i=3; i<argc; ++i) {
//         if (!strcmp(argv[i], "--crf") && i+1<argc)        opt.crf = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--preset") && i+1<argc) opt.preset = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--threads") && i+1<argc) opt.threads = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--row-mt") && i+1<argc)  opt.row_mt = std::stoi(argv[++i]);
//     }

//     AVFormatContext* ifmt = nullptr;
//     check(avformat_open_input(&ifmt, opt.in_path.c_str(), nullptr, nullptr), "open input");
//     check(avformat_find_stream_info(ifmt, nullptr), "find stream info");

//     const int v_idx = av_find_best_stream(ifmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
//     if (v_idx < 0) throw std::runtime_error("No video stream");

//     const int a_idx = av_find_best_stream(ifmt, AVMEDIA_TYPE_AUDIO, -1, v_idx, nullptr, 0); // may be <0

//     AVStream* in_vst = ifmt->streams[v_idx];
//     const AVCodec* vdec = avcodec_find_decoder(in_vst->codecpar->codec_id);
//     if (!vdec) throw std::runtime_error("Decoder not found");
//     AVCodecContext* vdec_ctx = avcodec_alloc_context3(vdec);
//     if (!vdec_ctx) throw std::runtime_error("alloc vdec ctx failed");
//     check(avcodec_parameters_to_context(vdec_ctx, in_vst->codecpar), "copy dec params");
//     check(avcodec_open2(vdec_ctx, vdec, nullptr), "open decoder");

//     // Input duration in seconds (0 if unknown)
//     const double in_dur = (ifmt->duration > 0) ? (ifmt->duration / (double)AV_TIME_BASE) : 0.0;

//     // Output context: auto by extension (.mkv/.mp4/.webm)
//     AVFormatContext* ofmt = nullptr;
//     check(avformat_alloc_output_context2(&ofmt, nullptr, nullptr, opt.out_path.c_str()), "alloc output");

//     // Video encoder: libvpx-vp9
//     const AVCodec* venc = avcodec_find_encoder_by_name("libvpx-vp9");
//     if (!venc) throw std::runtime_error("libvpx-vp9 encoder not found (FFmpeg must be built with --enable-libvpx)");

//     AVStream* out_vst = avformat_new_stream(ofmt, nullptr);
//     if (!out_vst) throw std::runtime_error("new video stream failed");

//     AVCodecContext* venc_ctx = avcodec_alloc_context3(venc);
//     if (!venc_ctx) throw std::runtime_error("alloc venc ctx failed");

//     // Basic encoding params
//     venc_ctx->width   = vdec_ctx->width;
//     venc_ctx->height  = vdec_ctx->height;
//     venc_ctx->pix_fmt = AV_PIX_FMT_YUV420P; // VP9 default 4:2:0

//     // Framerate/time_base
//     AVRational src_fr = in_vst->avg_frame_rate.num && in_vst->avg_frame_rate.den
//                         ? in_vst->avg_frame_rate
//                         : av_guess_frame_rate(ifmt, in_vst, nullptr);
//     if (!src_fr.num || !src_fr.den) src_fr = make_q(25, 1);
//     venc_ctx->time_base = av_inv_q(src_fr);

//     // Rate control: CRF
//     AVDictionary* enc_opts = nullptr;
//     av_dict_set(&enc_opts, "b", "0", 0); // b:v=0 for constant quality
//     char crf_str[16];  snprintf(crf_str, sizeof(crf_str), "%d", opt.crf);
//     av_dict_set(&enc_opts, "crf", crf_str, 0);
//     char cpu_used[8];  snprintf(cpu_used, sizeof(cpu_used), "%d", std::min(std::max(opt.preset,0),8));
//     av_dict_set(&enc_opts, "cpu-used", cpu_used, 0);
//     if (opt.row_mt) av_dict_set(&enc_opts, "row-mt", "1", 0);
//     if (opt.threads > 0) {
//         char th[8]; snprintf(th, sizeof(th), "%d", opt.threads);
//         av_dict_set(&enc_opts, "threads", th, 0);
//     }
//     av_opt_set(venc_ctx->priv_data, "lag-in-frames", "0", 0); // lower latency

//     if (ofmt->oformat->flags & AVFMT_GLOBALHEADER)
//         venc_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

//     check(avcodec_open2(venc_ctx, venc, &enc_opts), "open encoder");
//     av_dict_free(&enc_opts);

//     check(avcodec_parameters_from_context(out_vst->codecpar, venc_ctx), "copy enc params to out stream");
//     out_vst->time_base = venc_ctx->time_base;

//     // Audio: stream copy (note: WebM requires Opus/Vorbis; copying AAC into WebM will likely fail)
//     AVStream* out_ast = nullptr;
//     AVStream* in_ast  = nullptr;
//     if (a_idx >= 0) {
//         in_ast = ifmt->streams[a_idx];
//         out_ast = avformat_new_stream(ofmt, nullptr);
//         if (!out_ast) throw std::runtime_error("new audio stream failed");
//         check(avcodec_parameters_copy(out_ast->codecpar, in_ast->codecpar), "copy audio params");
//         out_ast->codecpar->codec_tag = 0;
//         out_ast->time_base = in_ast->time_base.num && in_ast->time_base.den ? in_ast->time_base : make_q(1, 48000);
//     }

//     // Open IO + header
//     if (!(ofmt->oformat->flags & AVFMT_NOFILE)) {
//         check(avio_open(&ofmt->pb, opt.out_path.c_str(), AVIO_FLAG_WRITE), "avio_open");
//     }
//     check(avformat_write_header(ofmt, nullptr), "write header");

//     // Scaling if needed
//     SwsContext* sws = nullptr;
//     AVFrame* sws_frame = nullptr;

//     auto alloc_frame = [](int w, int h, AVPixelFormat fmt)->AVFrame*{
//         AVFrame* f = av_frame_alloc();
//         f->format = fmt; f->width = w; f->height = h;
//         if (av_frame_get_buffer(f, 32) < 0) return (AVFrame*)nullptr;
//         return f;
//     };

//     AVPacket* ipkt = av_packet_alloc();
//     AVFrame*  vfrm = av_frame_alloc();
//     AVPacket* opkt = av_packet_alloc();

//     // ==== PROGRESS STATE ====
//     // auto     t0 = std::chrono::steady_clock::now();
//     // auto t_last = t0;
//     // uint64_t out_bytes = 0;     // count both video & audio
//     // uint64_t enc_frames = 0;    // encoded video frames
//     // int64_t  last_pts_written = 0; // last valid pts in encoder time_base
//     // ==== PROGRESS STATE ====
//     auto     t0 = std::chrono::steady_clock::now();
//     auto t_last = t0;
//     uint64_t out_bytes = 0;
//     uint64_t enc_frames = 0;
//     int64_t  last_pts_written = 0;     // (tak lagi dipakai untuk progress detik)
//     int64_t  last_dec_ts = 0;          // <-- NEW: timestamp sisi decode (time_base input)


//     // Main loop
//     while (av_read_frame(ifmt, ipkt) >= 0) {
//         if (ipkt->stream_index == v_idx) {
//             check(avcodec_send_packet(vdec_ctx, ipkt), "send pkt to decoder");
//             av_packet_unref(ipkt);

//             while (true) {
//                 int rr = avcodec_receive_frame(vdec_ctx, vfrm);
//                 if (rr == AVERROR(EAGAIN) || rr == AVERROR_EOF) break;
//                 check(rr, "receive frame");

//                 // Convert to YUV420P if needed
//                 if (vfrm->format != AV_PIX_FMT_YUV420P) {
//                     if (!sws) {
//                         sws = sws_getContext(vdec_ctx->width, vdec_ctx->height, (AVPixelFormat)vfrm->format,
//                                              venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P,
//                                              SWS_BILINEAR, nullptr, nullptr, nullptr);
//                         if (!sws) throw std::runtime_error("sws_getContext failed");
//                         sws_frame = alloc_frame(venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P);
//                         if (!sws_frame) throw std::runtime_error("alloc sws_frame failed");
//                     }
//                     check(sws_scale_frame(sws, sws_frame, vfrm), "sws_scale_frame");
//                     sws_frame->pts = av_rescale_q(vfrm->best_effort_timestamp, in_vst->time_base, venc_ctx->time_base);
//                     check(avcodec_send_frame(venc_ctx, sws_frame), "send frame to encoder");
//                 } else {
//                     AVFrame* enc_in = vfrm;
//                     enc_in->pts = av_rescale_q(vfrm->best_effort_timestamp, in_vst->time_base, venc_ctx->time_base);
//                     check(avcodec_send_frame(venc_ctx, enc_in), "send frame to encoder");
//                 }

//                 while (true) {
//                     int er = avcodec_receive_packet(venc_ctx, opkt);
//                     if (er == AVERROR(EAGAIN) || er == AVERROR_EOF) break;
//                     check(er, "receive enc pkt");

//                     av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//                     opkt->stream_index = out_vst->index;
//                     check(av_interleaved_write_frame(ofmt, opkt), "write video packet");

//                     // ==== UPDATE PROGRESS ====
//                     out_bytes += opkt->size;
//                     enc_frames++;

//                     // choose a valid pts for progress
//                     int64_t use_pts = (opkt->pts != AV_NOPTS_VALUE) ? opkt->pts
//                                   : (opkt->dts != AV_NOPTS_VALUE) ? opkt->dts
//                                   : last_pts_written;
//                     last_pts_written = use_pts;

//                     auto now = std::chrono::steady_clock::now();
//                     if (std::chrono::duration<double, std::milli>(now - t_last).count() >= 100.0) {
//                         const double elapsed = std::chrono::duration<double>(now - t0).count();
//                         const double processed_sec = av_q2d(out_vst->time_base) * (double)last_pts_written;
//                         const double speedX = safe_div(processed_sec, elapsed);
//                         const double fps    = safe_div((double)enc_frames, elapsed);
//                         const double mbps   = safe_div(out_bytes / (1024.0*1024.0), elapsed);
//                         const double percent= (in_dur > 0.0) ? std::min(100.0, safe_div(processed_sec, in_dur)*100.0) : 0.0;
//                         const double eta    = (speedX > 0.0 && in_dur > 0.0) ? (in_dur - processed_sec) / speedX : 0.0;

//                         fprintf(stderr, "\r[%.1f%%] %.1f fps | %.2fx | %.2f MB/s | out %.1f MB | ETA %.0fs   ",
//                                 percent, fps, speedX, mbps, out_bytes/(1024.0*1024.0), eta);
//                         fflush(stderr);
//                         t_last = now;
//                     }
//                     // ==========================

//                     av_packet_unref(opkt);
//                 }
//                 av_frame_unref(vfrm);
//             }
//         } else if (a_idx >= 0 && ipkt->stream_index == a_idx && out_ast) {
//             // Audio stream copy (count bytes too)
//             av_packet_rescale_ts(ipkt, in_ast->time_base, out_ast->time_base);
//             ipkt->stream_index = out_ast->index;
//             check(av_interleaved_write_frame(ofmt, ipkt), "write audio packet");
//             out_bytes += ipkt->size; // include audio bytes in throughput/output size
//             av_packet_unref(ipkt);
//         } else {
//             av_packet_unref(ipkt);
//         }
//     }

//     // Flush decoder
//     check(avcodec_send_packet(vdec_ctx, nullptr), "send flush to decoder");
//     while (true) {
//         int rr = avcodec_receive_frame(vdec_ctx, vfrm);
//         if (rr == AVERROR_EOF || rr == AVERROR(EAGAIN)) break;
//         check(rr, "receive frame (flush)");

//         AVFrame* enc_in = vfrm;
//         if (vfrm->format != AV_PIX_FMT_YUV420P) {
//             if (!sws) {
//                 sws = sws_getContext(vdec_ctx->width, vdec_ctx->height, (AVPixelFormat)vfrm->format,
//                                      venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P,
//                                      SWS_BILINEAR, nullptr, nullptr, nullptr);
//                 if (!sws) throw std::runtime_error("sws_getContext failed (flush)");
//                 sws_frame = alloc_frame(venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P);
//                 if (!sws_frame) throw std::runtime_error("alloc sws_frame failed (flush)");
//             }
//             check(sws_scale_frame(sws, sws_frame, vfrm), "sws_scale_frame (flush)");
//             sws_frame->pts = av_rescale_q(vfrm->best_effort_timestamp, in_vst->time_base, venc_ctx->time_base);
//             enc_in = sws_frame;
//         } else {
//             vfrm->pts = av_rescale_q(vfrm->best_effort_timestamp, in_vst->time_base, venc_ctx->time_base);
//         }
//         check(avcodec_send_frame(venc_ctx, enc_in), "send frame (flush)");
//         while (true) {
//             int er = avcodec_receive_packet(venc_ctx, opkt);
//             if (er == AVERROR(EAGAIN) || er == AVERROR_EOF) break;
//             check(er, "receive enc pkt (flush)");
//             av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//             opkt->stream_index = out_vst->index;
//             check(av_interleaved_write_frame(ofmt, opkt), "write video packet (flush)");

//             out_bytes += opkt->size;
//             enc_frames++;
//             int64_t use_pts = (opkt->pts != AV_NOPTS_VALUE) ? opkt->pts
//                           : (opkt->dts != AV_NOPTS_VALUE) ? opkt->dts
//                           : last_pts_written;
//             last_pts_written = use_pts;

//             av_packet_unref(opkt);
//         }
//         av_frame_unref(vfrm);
//     }

//     // Flush encoder
//     check(avcodec_send_frame(venc_ctx, nullptr), "send null frame to encoder");
//     while (true) {
//         int er = avcodec_receive_packet(venc_ctx, opkt);
//         if (er == AVERROR_EOF || er == AVERROR(EAGAIN)) break;
//         check(er, "receive enc pkt (final)");
//         av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//         opkt->stream_index = out_vst->index;
//         check(av_interleaved_write_frame(ofmt, opkt), "write final video packet");

//         out_bytes += opkt->size;
//         enc_frames++;
//         int64_t use_pts = (opkt->pts != AV_NOPTS_VALUE) ? opkt->pts
//                       : (opkt->dts != AV_NOPTS_VALUE) ? opkt->dts
//                       : last_pts_written;
//         last_pts_written = use_pts;

//         av_packet_unref(opkt);
//     }

//     check(av_write_trailer(ofmt), "write trailer");

//     // Final summary line
//     auto t_end  = std::chrono::steady_clock::now();
//     double elapsed = std::chrono::duration<double>(t_end - t0).count();
//     double processed_sec = av_q2d(out_vst->time_base) * (double)last_pts_written;
//     double speedX = safe_div(processed_sec, elapsed);
//     double fps    = safe_div((double)enc_frames, elapsed);
//     double mbps   = safe_div(out_bytes / (1024.0*1024.0), elapsed);
//     double percent= (in_dur > 0.0) ? std::min(100.0, safe_div(processed_sec, in_dur)*100.0) : 100.0;
//     fprintf(stderr, "\r[%.1f%%] %.1f fps | %.2fx | %.2f MB/s | out %.1f MB | time %.2fs      \n",
//             percent, fps, speedX, mbps, out_bytes/(1024.0*1024.0), elapsed);

//     if (!(ofmt->oformat->flags & AVFMT_NOFILE) && ofmt->pb) avio_closep(&ofmt->pb);

//     if (sws_frame) av_frame_free(&sws_frame);
//     if (sws) sws_freeContext(sws);
//     av_packet_free(&opkt);
//     av_frame_free(&vfrm);
//     av_packet_free(&ipkt);

//     avcodec_free_context(&venc_ctx);
//     avcodec_free_context(&vdec_ctx);

//     avformat_free_context(ofmt);
//     avformat_close_input(&ifmt);

//     std::cout << "Done: " << opt.out_path << "\n";
//     return 0;
// }


// // vp9_transcoder.cpp — FFmpeg + libvpx-vp9 with realtime progress (stable)
// #include <iostream>
// #include <string>
// #include <vector>
// #include <stdexcept>
// #include <cstring>
// #include <chrono>
// #include <algorithm>
// #include <cinttypes>

// extern "C" {
// #include <libavformat/avformat.h>
// #include <libavcodec/avcodec.h>
// #include <libswscale/swscale.h>
// #include <libavutil/imgutils.h>
// #include <libavutil/opt.h>
// }

// struct Options {
//     std::string in_path;
//     std::string out_path;
//     int crf = 30;     // 4..63 (VP9). Smaller = better quality
//     int preset = 4;   // maps to libvpx cpu-used (0 slow/better .. 8 fast)
//     int threads = 0;  // 0 = auto
//     int row_mt = 1;   // VP9 row-based multithreading
// };

// static inline double safe_div(double a, double b) { return (b > 1e-9) ? (a/b) : 0.0; }

// static void check(int rc, const char* msg) {
//     if (rc < 0) {
//         char err[256];
//         av_strerror(rc, err, sizeof(err));
//         throw std::runtime_error(std::string(msg) + ": " + err);
//     }
// }

// static AVRational make_q(int num, int den){ AVRational q{num, den}; return q; }

// int main(int argc, char** argv) {
//     av_log_set_level(AV_LOG_INFO);

//     if (argc < 3) {
//         std::cerr << "Usage: " << argv[0]
//                   << " <input> <output.{mkv|mp4|webm}>"
//                   << " [--crf N] [--preset 0-8] [--threads N] [--row-mt 0|1]\n";
//         return 1;
//     }

//     Options opt;
//     opt.in_path = argv[1];
//     opt.out_path = argv[2];
//     for (int i=3; i<argc; ++i) {
//         if (!strcmp(argv[i], "--crf") && i+1<argc)        opt.crf = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--preset") && i+1<argc) opt.preset = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--threads") && i+1<argc) opt.threads = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--row-mt") && i+1<argc)  opt.row_mt = std::stoi(argv[++i]);
//     }

//     AVFormatContext* ifmt = nullptr;
//     check(avformat_open_input(&ifmt, opt.in_path.c_str(), nullptr, nullptr), "open input");
//     check(avformat_find_stream_info(ifmt, nullptr), "find stream info");

//     const int v_idx = av_find_best_stream(ifmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
//     if (v_idx < 0) throw std::runtime_error("No video stream");
//     const int a_idx = av_find_best_stream(ifmt, AVMEDIA_TYPE_AUDIO, -1, v_idx, nullptr, 0); // may be <0

//     AVStream* in_vst = ifmt->streams[v_idx];
//     const AVCodec* vdec = avcodec_find_decoder(in_vst->codecpar->codec_id);
//     if (!vdec) throw std::runtime_error("Decoder not found");
//     AVCodecContext* vdec_ctx = avcodec_alloc_context3(vdec);
//     if (!vdec_ctx) throw std::runtime_error("alloc vdec ctx failed");
//     check(avcodec_parameters_to_context(vdec_ctx, in_vst->codecpar), "copy dec params");
//     check(avcodec_open2(vdec_ctx, vdec, nullptr), "open decoder");

//     // Input duration in seconds (0 if unknown)
//     const double in_dur = (ifmt->duration > 0) ? (ifmt->duration / (double)AV_TIME_BASE) : 0.0;

//     // Output context: auto by extension (.mkv/.mp4/.webm)
//     AVFormatContext* ofmt = nullptr;
//     check(avformat_alloc_output_context2(&ofmt, nullptr, nullptr, opt.out_path.c_str()), "alloc output");

//     // Video encoder: libvpx-vp9
//     const AVCodec* venc = avcodec_find_encoder_by_name("libvpx-vp9");
//     if (!venc) throw std::runtime_error("libvpx-vp9 encoder not found (FFmpeg must be built with --enable-libvpx)");

//     AVStream* out_vst = avformat_new_stream(ofmt, nullptr);
//     if (!out_vst) throw std::runtime_error("new video stream failed");

//     AVCodecContext* venc_ctx = avcodec_alloc_context3(venc);
//     if (!venc_ctx) throw std::runtime_error("alloc venc ctx failed");

//     // Basic encoding params
//     venc_ctx->width   = vdec_ctx->width;
//     venc_ctx->height  = vdec_ctx->height;
//     venc_ctx->pix_fmt = AV_PIX_FMT_YUV420P; // VP9 default 4:2:0

//     // Framerate/time_base
//     AVRational src_fr = in_vst->avg_frame_rate.num && in_vst->avg_frame_rate.den
//                         ? in_vst->avg_frame_rate
//                         : av_guess_frame_rate(ifmt, in_vst, nullptr);
//     if (!src_fr.num || !src_fr.den) src_fr = make_q(25, 1);
//     venc_ctx->time_base = av_inv_q(src_fr);

//     // Rate control: CRF
//     AVDictionary* enc_opts = nullptr;
//     av_dict_set(&enc_opts, "b", "0", 0); // b:v=0 for constant quality
//     char crf_str[16];  snprintf(crf_str, sizeof(crf_str), "%d", opt.crf);
//     av_dict_set(&enc_opts, "crf", crf_str, 0);
//     char cpu_used[8];  snprintf(cpu_used, sizeof(cpu_used), "%d", std::min(std::max(opt.preset,0),8));
//     av_dict_set(&enc_opts, "cpu-used", cpu_used, 0);
//     if (opt.row_mt) av_dict_set(&enc_opts, "row-mt", "1", 0);
//     if (opt.threads > 0) {
//         char th[8]; snprintf(th, sizeof(th), "%d", opt.threads);
//         av_dict_set(&enc_opts, "threads", th, 0);
//     }
//     av_opt_set(venc_ctx->priv_data, "lag-in-frames", "0", 0); // lower latency

//     if (ofmt->oformat->flags & AVFMT_GLOBALHEADER)
//         venc_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

//     check(avcodec_open2(venc_ctx, venc, &enc_opts), "open encoder");
//     av_dict_free(&enc_opts);

//     check(avcodec_parameters_from_context(out_vst->codecpar, venc_ctx), "copy enc params to out stream");
//     out_vst->time_base = venc_ctx->time_base;

//     // Audio: stream copy (note: WebM requires Opus/Vorbis; copying AAC into WebM will likely fail)
//     AVStream* out_ast = nullptr;
//     AVStream* in_ast  = nullptr;
//     if (a_idx >= 0) {
//         in_ast = ifmt->streams[a_idx];
//         out_ast = avformat_new_stream(ofmt, nullptr);
//         if (!out_ast) throw std::runtime_error("new audio stream failed");
//         check(avcodec_parameters_copy(out_ast->codecpar, in_ast->codecpar), "copy audio params");
//         out_ast->codecpar->codec_tag = 0;
//         out_ast->time_base = in_ast->time_base.num && in_ast->time_base.den ? in_ast->time_base : make_q(1, 48000);
//     }

//     // Open IO + header
//     if (!(ofmt->oformat->flags & AVFMT_NOFILE)) {
//         check(avio_open(&ofmt->pb, opt.out_path.c_str(), AVIO_FLAG_WRITE), "avio_open");
//     }
//     check(avformat_write_header(ofmt, nullptr), "write header");

//     // Print muxer/config info (helpful)
//     fprintf(stderr, "Container=%s | crf=%d cpu-used=%d row-mt=%d threads=%d\n",
//             ofmt->oformat->name, opt.crf, std::min(std::max(opt.preset,0),8), opt.row_mt, opt.threads);

//     // Scaling if needed
//     SwsContext* sws = nullptr;
//     AVFrame* sws_frame = nullptr;

//     auto alloc_frame = [](int w, int h, AVPixelFormat fmt)->AVFrame*{
//         AVFrame* f = av_frame_alloc();
//         f->format = fmt; f->width = w; f->height = h;
//         if (av_frame_get_buffer(f, 32) < 0) return (AVFrame*)nullptr;
//         return f;
//     };

//     AVPacket* ipkt = av_packet_alloc();
//     AVFrame*  vfrm = av_frame_alloc();
//     AVPacket* opkt = av_packet_alloc();

//     // ==== PROGRESS STATE ====
//     auto     t0 = std::chrono::steady_clock::now();
//     auto t_last = t0;
//     uint64_t out_bytes = 0;     // total bytes written (video+audio)
//     uint64_t enc_frames = 0;    // encoded video frames (for FPS)
//     int64_t  last_dec_ts = 0;   // last decode-side TS (input time_base)
//     uint64_t bytes_sum = 0;   // akumulator ukuran paket (video+audio)

//     // Main loop
//     while (av_read_frame(ifmt, ipkt) >= 0) {
//         if (ipkt->stream_index == v_idx) {
//             check(avcodec_send_packet(vdec_ctx, ipkt), "send pkt to decoder");
//             av_packet_unref(ipkt);

//             while (true) {
//                 int rr = avcodec_receive_frame(vdec_ctx, vfrm);
//                 if (rr == AVERROR(EAGAIN) || rr == AVERROR_EOF) break;
//                 check(rr, "receive frame");

//                 // Update progress using decode-side timestamp (stable)
//                 int64_t bef = (vfrm->best_effort_timestamp != AV_NOPTS_VALUE)
//                                 ? vfrm->best_effort_timestamp
//                                 : (vfrm->pts != AV_NOPTS_VALUE ? vfrm->pts : last_dec_ts);
//                 last_dec_ts = bef;

//                 // Convert to YUV420P if needed
//                 if (vfrm->format != AV_PIX_FMT_YUV420P) {
//                     if (!sws) {
//                         sws = sws_getContext(vdec_ctx->width, vdec_ctx->height, (AVPixelFormat)vfrm->format,
//                                              venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P,
//                                              SWS_BILINEAR, nullptr, nullptr, nullptr);
//                         if (!sws) throw std::runtime_error("sws_getContext failed");
//                         sws_frame = alloc_frame(venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P);
//                         if (!sws_frame) throw std::runtime_error("alloc sws_frame failed");
//                     }
//                     check(sws_scale_frame(sws, sws_frame, vfrm), "sws_scale_frame");
//                     sws_frame->pts = av_rescale_q(bef, in_vst->time_base, venc_ctx->time_base);
//                     check(avcodec_send_frame(venc_ctx, sws_frame), "send frame to encoder");
//                 } else {
//                     vfrm->pts = av_rescale_q(bef, in_vst->time_base, venc_ctx->time_base);
//                     check(avcodec_send_frame(venc_ctx, vfrm), "send frame to encoder");
//                 }

//                 while (true) {
//                     int er = avcodec_receive_packet(venc_ctx, opkt);
//                     if (er == AVERROR(EAGAIN) || er == AVERROR_EOF) break;
//                     check(er, "receive enc pkt");

//                     av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//                     opkt->stream_index = out_vst->index;
//                     check(av_interleaved_write_frame(ofmt, opkt), "write video packet");

//                     // enc_frames++;
//                     // // total bytes from file position (accurate, includes mux overhead & audio)
//                     // if (ofmt->pb) {
//                     //     int64_t pos = avio_tell(ofmt->pb);
//                     //     if (pos > 0) out_bytes = (uint64_t)pos;
//                     // }
                    
//                     enc_frames++;
//                     bytes_sum += opkt->size;                             // <— TAMBAH INI

//                     // total tertulis: gunakan nilai maksimum antara akumulator dan posisi file
//                     uint64_t told = 0;
//                     if (ofmt->pb) {
//                         int64_t pos = avio_tell(ofmt->pb);
//                         if (pos > 0) told = (uint64_t)pos;
//                     }
//                     out_bytes = std::max(bytes_sum, told);

//                     // progress print ~100ms
//                     auto now = std::chrono::steady_clock::now();
//                     if (std::chrono::duration<double, std::milli>(now - t_last).count() >= 100.0) {
//                         const double elapsed = std::chrono::duration<double>(now - t0).count();
//                         const double processed_sec = av_q2d(in_vst->time_base) * (double)last_dec_ts;
//                         const double speedX = safe_div(processed_sec, elapsed);
//                         const double fps    = safe_div((double)enc_frames, elapsed);
//                         const double mbps   = safe_div(out_bytes / (1024.0*1024.0), elapsed);
//                         const double percent= (in_dur > 0.0) ? std::min(100.0, safe_div(processed_sec, in_dur)*100.0) : 0.0;
//                         const double eta    = (speedX > 0.0 && in_dur > 0.0) ? (in_dur - processed_sec) / speedX : 0.0;

//                         fprintf(stderr, "\r[%.1f%%] %.1f fps | %.2fx | %.2f MB/s | out %.1f MB | ETA %.0fs   ",
//                                 percent, fps, speedX, mbps, out_bytes/(1024.0*1024.0), eta);
//                         fflush(stderr);
//                         t_last = now;
//                     }

//                     av_packet_unref(opkt);
//                 }
//                 av_frame_unref(vfrm);
//             }
//         } else if (a_idx >= 0 && ipkt->stream_index == a_idx && out_ast) {
//             // Audio stream copy
//             av_packet_rescale_ts(ipkt, in_ast->time_base, out_ast->time_base);
//             ipkt->stream_index = out_ast->index;
//             check(av_interleaved_write_frame(ofmt, ipkt), "write audio packet");

//             // if (ofmt->pb) {
//             //     int64_t pos = avio_tell(ofmt->pb);
//             //     if (pos > 0) out_bytes = (uint64_t)pos;
//             // }
//             // av_packet_unref(ipkt);

//             bytes_sum += ipkt->size;                              // <— TAMBAH INI

//             uint64_t told = 0;
//             if (ofmt->pb) {
//                 int64_t pos = avio_tell(ofmt->pb);
//                 if (pos > 0) told = (uint64_t)pos;
//             }
//             out_bytes = std::max(bytes_sum, told);

//             av_packet_unref(ipkt);
//         } else {
//             av_packet_unref(ipkt);
//         }
//     }

//     // Flush decoder
//     check(avcodec_send_packet(vdec_ctx, nullptr), "send flush to decoder");
//     while (true) {
//         int rr = avcodec_receive_frame(vdec_ctx, vfrm);
//         if (rr == AVERROR_EOF || rr == AVERROR(EAGAIN)) break;
//         check(rr, "receive frame (flush)");

//         int64_t bef = (vfrm->best_effort_timestamp != AV_NOPTS_VALUE)
//                         ? vfrm->best_effort_timestamp
//                         : (vfrm->pts != AV_NOPTS_VALUE ? vfrm->pts : last_dec_ts);
//         last_dec_ts = bef;

//         if (vfrm->format != AV_PIX_FMT_YUV420P) {
//             if (!sws) {
//                 sws = sws_getContext(vdec_ctx->width, vdec_ctx->height, (AVPixelFormat)vfrm->format,
//                                      venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P,
//                                      SWS_BILINEAR, nullptr, nullptr, nullptr);
//                 if (!sws) throw std::runtime_error("sws_getContext failed (flush)");
//                 sws_frame = alloc_frame(venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P);
//                 if (!sws_frame) throw std::runtime_error("alloc sws_frame failed (flush)");
//             }
//             check(sws_scale_frame(sws, sws_frame, vfrm), "sws_scale_frame (flush)");
//             sws_frame->pts = av_rescale_q(bef, in_vst->time_base, venc_ctx->time_base);
//             check(avcodec_send_frame(venc_ctx, sws_frame), "send frame (flush)");
//         } else {
//             vfrm->pts = av_rescale_q(bef, in_vst->time_base, venc_ctx->time_base);
//             check(avcodec_send_frame(venc_ctx, vfrm), "send frame (flush)");
//         }

//         while (true) {
//             int er = avcodec_receive_packet(venc_ctx, opkt);
//             if (er == AVERROR(EAGAIN) || er == AVERROR_EOF) break;
//             check(er, "receive enc pkt (flush)");
//             av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//             opkt->stream_index = out_vst->index;
//             check(av_interleaved_write_frame(ofmt, opkt), "write video packet (flush)");

//             // enc_frames++;
//             // if (ofmt->pb) {
//             //     int64_t pos = avio_tell(ofmt->pb);
//             //     if (pos > 0) out_bytes = (uint64_t)pos;
//             // }
//             // av_packet_unref(opkt);
//             enc_frames++;
//             bytes_sum += opkt->size;                             // <— TAMBAH INI

//             // total tertulis: gunakan nilai maksimum antara akumulator dan posisi file
//             uint64_t told = 0;
//             if (ofmt->pb) {
//                 int64_t pos = avio_tell(ofmt->pb);
//                 if (pos > 0) told = (uint64_t)pos;
//             }
//             out_bytes = std::max(bytes_sum, told);
//         }
//         av_frame_unref(vfrm);
//     }

//     // Flush encoder
//     check(avcodec_send_frame(venc_ctx, nullptr), "send null frame to encoder");
//     while (true) {
//         int er = avcodec_receive_packet(venc_ctx, opkt);
//         if (er == AVERROR_EOF || er == AVERROR(EAGAIN)) break;
//         check(er, "receive enc pkt (final)");
//         av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//         opkt->stream_index = out_vst->index;
//         check(av_interleaved_write_frame(ofmt, opkt), "write final video packet");

//         enc_frames++;
//         if (ofmt->pb) {
//             int64_t pos = avio_tell(ofmt->pb);
//             if (pos > 0) out_bytes = (uint64_t)pos;
//         }
//         av_packet_unref(opkt);
//     }

//     check(av_write_trailer(ofmt), "write trailer");

//     // Final summary line
//     auto t_end  = std::chrono::steady_clock::now();
//     double elapsed = std::chrono::duration<double>(t_end - t0).count();
//     double processed_sec = av_q2d(in_vst->time_base) * (double)last_dec_ts;
//     double speedX = safe_div(processed_sec, elapsed);
//     double fps    = safe_div((double)enc_frames, elapsed);
//     double mbps   = safe_div(out_bytes / (1024.0*1024.0), elapsed);
//     double percent= (in_dur > 0.0) ? std::min(100.0, safe_div(processed_sec, in_dur)*100.0) : 100.0;
//     fprintf(stderr, "[%.1f%%] %.1f fps | %.2fx | %.2f MB/s | out %.1f MB | time %.2fs\n",
//             percent, fps, speedX, mbps, out_bytes/(1024.0*1024.0), elapsed);

//     if (!(ofmt->oformat->flags & AVFMT_NOFILE) && ofmt->pb) avio_closep(&ofmt->pb);

//     if (sws_frame) av_frame_free(&sws_frame);
//     if (sws) sws_freeContext(sws);
//     av_packet_free(&opkt);
//     av_frame_free(&vfrm);
//     av_packet_free(&ipkt);

//     avcodec_free_context(&venc_ctx);
//     avcodec_free_context(&vdec_ctx);

//     avformat_free_context(ofmt);
//     avformat_close_input(&ifmt);

//     std::cout << "Done: " << opt.out_path << "\n";
//     return 0;
// }

// vp9_transcoder.cpp — FFmpeg + libvpx-vp9 with realtime progress
// #include <iostream>
// #include <string>
// #include <stdexcept>
// #include <cstring>
// #include <chrono>
// #include <algorithm>
// #include <cinttypes>

// extern "C" {
// #include <libavformat/avformat.h>
// #include <libavcodec/avcodec.h>
// #include <libswscale/swscale.h>
// #include <libavutil/imgutils.h>
// #include <libavutil/opt.h>
// }

// struct Options {
//     std::string in_path;
//     std::string out_path;
//     int crf = 30;     // 4..63 (VP9). Smaller = better
//     int preset = 4;   // libvpx cpu-used (0 slow/better .. 8 fast)
//     int threads = 0;  // 0 = auto
//     int row_mt = 1;   // VP9 row-based multithreading
// };

// static inline double safe_div(double a, double b) { return (b > 1e-9) ? (a/b) : 0.0; }

// static void check(int rc, const char* msg) {
//     if (rc < 0) {
//         char err[256]; av_strerror(rc, err, sizeof(err));
//         throw std::runtime_error(std::string(msg) + ": " + err);
//     }
// }
// static AVRational make_q(int num, int den){ AVRational q{num, den}; return q; }

// int main(int argc, char** argv) {
//     av_log_set_level(AV_LOG_INFO);

//     if (argc < 3) {
//         std::cerr << "Usage: " << argv[0]
//                   << " <input> <output.{mkv|mp4|webm}>"
//                   << " [--crf N] [--preset 0-8] [--threads N] [--row-mt 0|1]\n";
//         return 1;
//     }

//     Options opt;
//     opt.in_path = argv[1];
//     opt.out_path = argv[2];
//     for (int i=3; i<argc; ++i) {
//         if (!strcmp(argv[i], "--crf") && i+1<argc)        opt.crf = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--preset") && i+1<argc) opt.preset = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--threads") && i+1<argc) opt.threads = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--row-mt") && i+1<argc)  opt.row_mt = std::stoi(argv[++i]);
//     }

//     AVFormatContext* ifmt = nullptr;
//     check(avformat_open_input(&ifmt, opt.in_path.c_str(), nullptr, nullptr), "open input");
//     check(avformat_find_stream_info(ifmt, nullptr), "find stream info");

//     const int v_idx = av_find_best_stream(ifmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
//     if (v_idx < 0) throw std::runtime_error("No video stream");
//     const int a_idx = av_find_best_stream(ifmt, AVMEDIA_TYPE_AUDIO, -1, v_idx, nullptr, 0); // may be <0

//     AVStream* in_vst = ifmt->streams[v_idx];
//     const AVCodec* vdec = avcodec_find_decoder(in_vst->codecpar->codec_id);
//     if (!vdec) throw std::runtime_error("Decoder not found");
//     AVCodecContext* vdec_ctx = avcodec_alloc_context3(vdec);
//     if (!vdec_ctx) throw std::runtime_error("alloc vdec ctx failed");
//     check(avcodec_parameters_to_context(vdec_ctx, in_vst->codecpar), "copy dec params");
//     check(avcodec_open2(vdec_ctx, vdec, nullptr), "open decoder");

//     // Input duration in seconds (0 if unknown)
//     const double in_dur = (ifmt->duration > 0) ? (ifmt->duration / (double)AV_TIME_BASE) : 0.0;

//     // Output context: auto by extension
//     AVFormatContext* ofmt = nullptr;
//     check(avformat_alloc_output_context2(&ofmt, nullptr, nullptr, opt.out_path.c_str()), "alloc output");

//     // Video encoder: libvpx-vp9
//     const AVCodec* venc = avcodec_find_encoder_by_name("libvpx-vp9");
//     if (!venc) throw std::runtime_error("libvpx-vp9 encoder not found (FFmpeg must have --enable-libvpx)");

//     AVStream* out_vst = avformat_new_stream(ofmt, nullptr);
//     if (!out_vst) throw std::runtime_error("new video stream failed");

//     AVCodecContext* venc_ctx = avcodec_alloc_context3(venc);
//     if (!venc_ctx) throw std::runtime_error("alloc venc ctx failed");

//     // Basic encoding params
//     venc_ctx->width   = vdec_ctx->width;
//     venc_ctx->height  = vdec_ctx->height;
//     venc_ctx->pix_fmt = AV_PIX_FMT_YUV420P;

//     // Framerate/time_base
//     AVRational src_fr = in_vst->avg_frame_rate.num && in_vst->avg_frame_rate.den
//                         ? in_vst->avg_frame_rate
//                         : av_guess_frame_rate(ifmt, in_vst, nullptr);
//     if (!src_fr.num || !src_fr.den) src_fr = make_q(25, 1);
//     venc_ctx->time_base = av_inv_q(src_fr);

//     // Rate control: CRF
//     AVDictionary* enc_opts = nullptr;
//     av_dict_set(&enc_opts, "b", "0", 0); // constant quality (b:v=0)
//     char crf_str[16];  snprintf(crf_str, sizeof(crf_str), "%d", opt.crf);
//     av_dict_set(&enc_opts, "crf", crf_str, 0);
//     char cpu_used[8];  snprintf(cpu_used, sizeof(cpu_used), "%d", std::min(std::max(opt.preset,0),8));
//     av_dict_set(&enc_opts, "cpu-used", cpu_used, 0);
//     if (opt.row_mt) av_dict_set(&enc_opts, "row-mt", "1", 0);
//     if (opt.threads > 0) {
//         char th[8]; snprintf(th, sizeof(th), "%d", opt.threads);
//         av_dict_set(&enc_opts, "threads", th, 0);
//     }
//     av_opt_set(venc_ctx->priv_data, "lag-in-frames", "0", 0); // lower latency

//     if (ofmt->oformat->flags & AVFMT_GLOBALHEADER)
//         venc_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

//     check(avcodec_open2(venc_ctx, venc, &enc_opts), "open encoder");
//     av_dict_free(&enc_opts);

//     check(avcodec_parameters_from_context(out_vst->codecpar, venc_ctx), "copy enc params");
//     out_vst->time_base = venc_ctx->time_base;

//     // Audio: stream copy (ingat: WebM butuh Opus/Vorbis)
//     AVStream* out_ast = nullptr;
//     AVStream* in_ast  = nullptr;
//     if (a_idx >= 0) {
//         in_ast = ifmt->streams[a_idx];
//         out_ast = avformat_new_stream(ofmt, nullptr);
//         if (!out_ast) throw std::runtime_error("new audio stream failed");
//         check(avcodec_parameters_copy(out_ast->codecpar, in_ast->codecpar), "copy audio params");
//         out_ast->codecpar->codec_tag = 0;
//         out_ast->time_base = in_ast->time_base.num && in_ast->time_base.den ? in_ast->time_base : make_q(1, 48000);
//     }

//     // Open IO + header
//     if (!(ofmt->oformat->flags & AVFMT_NOFILE)) {
//         check(avio_open(&ofmt->pb, opt.out_path.c_str(), AVIO_FLAG_WRITE), "avio_open");
//     }
//     check(avformat_write_header(ofmt, nullptr), "write header");

//     // Info log
//     fprintf(stderr, "Container=%s | crf=%d cpu-used=%d row-mt=%d threads=%d\n",
//             ofmt->oformat->name, opt.crf, std::min(std::max(opt.preset,0),8), opt.row_mt, opt.threads);

//     // Scaling if needed
//     SwsContext* sws = nullptr;
//     AVFrame* sws_frame = nullptr;
//     auto alloc_frame = [](int w, int h, AVPixelFormat fmt)->AVFrame*{
//         AVFrame* f = av_frame_alloc();
//         f->format = fmt; f->width = w; f->height = h;
//         if (av_frame_get_buffer(f, 32) < 0) return (AVFrame*)nullptr;
//         return f;
//     };

//     AVPacket* ipkt = av_packet_alloc();
//     AVFrame*  vfrm = av_frame_alloc();
//     AVPacket* opkt = av_packet_alloc();

//     // ==== PROGRESS STATE ====
//     auto     t0 = std::chrono::steady_clock::now();
//     auto t_last = t0;
//     uint64_t bytes_sum  = 0;   // akumulator ukuran paket (V+A)
//     uint64_t out_bytes  = 0;   // total tertulis (max(bytes_sum, avio_tell))
//     uint64_t enc_frames = 0;   // frame video encoded (FPS)
//     int64_t  last_dec_ts = 0;  // TS sisi decode (input time_base)

//     auto update_bytes = [&](size_t add){
//         bytes_sum += add;
//         uint64_t told = 0;
//         if (ofmt->pb) {
//             int64_t pos = avio_tell(ofmt->pb);
//             if (pos > 0) told = (uint64_t)pos;
//         }
//         out_bytes = std::max(bytes_sum, told);
//     };

//     // Main loop
//     while (av_read_frame(ifmt, ipkt) >= 0) {
//         if (ipkt->stream_index == v_idx) {
//             check(avcodec_send_packet(vdec_ctx, ipkt), "send pkt to decoder");
//             av_packet_unref(ipkt);

//             while (true) {
//                 int rr = avcodec_receive_frame(vdec_ctx, vfrm);
//                 if (rr == AVERROR(EAGAIN) || rr == AVERROR_EOF) break;
//                 check(rr, "receive frame");

//                 // progress waktu pakai TS decode
//                 int64_t bef = (vfrm->best_effort_timestamp != AV_NOPTS_VALUE)
//                                 ? vfrm->best_effort_timestamp
//                                 : (vfrm->pts != AV_NOPTS_VALUE ? vfrm->pts : last_dec_ts);
//                 last_dec_ts = bef;

//                 // convert jika perlu
//                 if (vfrm->format != AV_PIX_FMT_YUV420P) {
//                     if (!sws) {
//                         sws = sws_getContext(vdec_ctx->width, vdec_ctx->height, (AVPixelFormat)vfrm->format,
//                                              venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P,
//                                              SWS_BILINEAR, nullptr, nullptr, nullptr);
//                         if (!sws) throw std::runtime_error("sws_getContext failed");
//                         sws_frame = alloc_frame(venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P);
//                         if (!sws_frame) throw std::runtime_error("alloc sws_frame failed");
//                     }
//                     check(sws_scale_frame(sws, sws_frame, vfrm), "sws_scale_frame");
//                     sws_frame->pts = av_rescale_q(bef, in_vst->time_base, venc_ctx->time_base);
//                     check(avcodec_send_frame(venc_ctx, sws_frame), "send frame to encoder");
//                 } else {
//                     vfrm->pts = av_rescale_q(bef, in_vst->time_base, venc_ctx->time_base);
//                     check(avcodec_send_frame(venc_ctx, vfrm), "send frame to encoder");
//                 }

//                 while (true) {
//                     int er = avcodec_receive_packet(venc_ctx, opkt);
//                     if (er == AVERROR(EAGAIN) || er == AVERROR_EOF) break;
//                     check(er, "receive enc pkt");

//                     av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//                     opkt->stream_index = out_vst->index;
//                     check(av_interleaved_write_frame(ofmt, opkt), "write video packet");

//                     enc_frames++;
//                     update_bytes(opkt->size);

//                     // print progress tiap ~100 ms
//                     auto now = std::chrono::steady_clock::now();
//                     if (std::chrono::duration<double, std::milli>(now - t_last).count() >= 100.0) {
//                         const double elapsed = std::chrono::duration<double>(now - t0).count();
//                         const double processed_sec = av_q2d(in_vst->time_base) * (double)last_dec_ts;
//                         const double speedX = safe_div(processed_sec, elapsed);
//                         const double fps    = safe_div((double)enc_frames, elapsed);
//                         const double mbps   = safe_div(out_bytes / (1024.0*1024.0), elapsed);
//                         const double percent= (in_dur > 0.0) ? std::min(100.0, safe_div(processed_sec, in_dur)*100.0) : 0.0;
//                         const double eta    = (speedX > 0.0 && in_dur > 0.0) ? (in_dur - processed_sec) / speedX : 0.0;

//                         fprintf(stderr, "\r[%.1f%%] %.1f fps | %.2fx | %.2f MB/s | out %.1f MB | ETA %.0fs   ",
//                                 percent, fps, speedX, mbps, out_bytes/(1024.0*1024.0), eta);
//                         fflush(stderr);
//                         t_last = now;
//                     }

//                     av_packet_unref(opkt);
//                 }
//                 av_frame_unref(vfrm);
//             }
//         } else if (a_idx >= 0 && ipkt->stream_index == a_idx && out_ast) {
//             // audio copy
//             av_packet_rescale_ts(ipkt, in_ast->time_base, out_ast->time_base);
//             ipkt->stream_index = out_ast->index;
//             check(av_interleaved_write_frame(ofmt, ipkt), "write audio packet");
//             update_bytes(ipkt->size);
//             av_packet_unref(ipkt);
//         } else {
//             av_packet_unref(ipkt);
//         }
//     }

//     // Flush decoder
//     check(avcodec_send_packet(vdec_ctx, nullptr), "send flush to decoder");
//     while (true) {
//         int rr = avcodec_receive_frame(vdec_ctx, vfrm);
//         if (rr == AVERROR_EOF || rr == AVERROR(EAGAIN)) break;
//         check(rr, "receive frame (flush)");

//         int64_t bef = (vfrm->best_effort_timestamp != AV_NOPTS_VALUE)
//                         ? vfrm->best_effort_timestamp
//                         : (vfrm->pts != AV_NOPTS_VALUE ? vfrm->pts : last_dec_ts);
//         last_dec_ts = bef;

//         if (vfrm->format != AV_PIX_FMT_YUV420P) {
//             if (!sws) {
//                 sws = sws_getContext(vdec_ctx->width, vdec_ctx->height, (AVPixelFormat)vfrm->format,
//                                      venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P,
//                                      SWS_BILINEAR, nullptr, nullptr, nullptr);
//                 if (!sws) throw std::runtime_error("sws_getContext failed (flush)");
//                 sws_frame = alloc_frame(venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P);
//                 if (!sws_frame) throw std::runtime_error("alloc sws_frame failed (flush)");
//             }
//             check(sws_scale_frame(sws, sws_frame, vfrm), "sws_scale_frame (flush)");
//             sws_frame->pts = av_rescale_q(bef, in_vst->time_base, venc_ctx->time_base);
//             check(avcodec_send_frame(venc_ctx, sws_frame), "send frame (flush)");
//         } else {
//             vfrm->pts = av_rescale_q(bef, in_vst->time_base, venc_ctx->time_base);
//             check(avcodec_send_frame(venc_ctx, vfrm), "send frame (flush)");
//         }

//         while (true) {
//             int er = avcodec_receive_packet(venc_ctx, opkt);
//             if (er == AVERROR(EAGAIN) || er == AVERROR_EOF) break;
//             check(er, "receive enc pkt (flush)");
//             av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//             opkt->stream_index = out_vst->index;
//             check(av_interleaved_write_frame(ofmt, opkt), "write video packet (flush)");

//             enc_frames++;
//             update_bytes(opkt->size);
//             av_packet_unref(opkt);
//         }
//         av_frame_unref(vfrm);
//     }

//     // Flush encoder
//     check(avcodec_send_frame(venc_ctx, nullptr), "send null frame to encoder");
//     while (true) {
//         int er = avcodec_receive_packet(venc_ctx, opkt);
//         if (er == AVERROR_EOF || er == AVERROR(EAGAIN)) break;
//         check(er, "receive enc pkt (final)");
//         av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//         opkt->stream_index = out_vst->index;
//         check(av_interleaved_write_frame(ofmt, opkt), "write final video packet");

//         enc_frames++;
//         update_bytes(opkt->size);
//         av_packet_unref(opkt);
//     }

//     check(av_write_trailer(ofmt), "write trailer");

//     // Final summary
//     auto t_end  = std::chrono::steady_clock::now();
//     double elapsed = std::chrono::duration<double>(t_end - t0).count();
//     double processed_sec = av_q2d(in_vst->time_base) * (double)last_dec_ts;
//     double speedX = safe_div(processed_sec, elapsed);
//     double fps    = safe_div((double)enc_frames, elapsed);
//     double mbps   = safe_div(out_bytes / (1024.0*1024.0), elapsed);
//     double percent= (in_dur > 0.0) ? std::min(100.0, safe_div(processed_sec, in_dur)*100.0) : 100.0;
//     fprintf(stderr, "[%.1f%%] %.1f fps | %.2fx | %.2f MB/s | out %.1f MB | time %.2fs\n",
//             percent, fps, speedX, mbps, out_bytes/(1024.0*1024.0), elapsed);

//     if (!(ofmt->oformat->flags & AVFMT_NOFILE) && ofmt->pb) avio_closep(&ofmt->pb);

//     if (sws_frame) av_frame_free(&sws_frame);
//     if (sws) sws_freeContext(sws);
//     av_packet_free(&opkt);
//     av_frame_free(&vfrm);
//     av_packet_free(&ipkt);
//     avcodec_free_context(&venc_ctx);
//     avcodec_free_context(&vdec_ctx);
//     avformat_free_context(ofmt);
//     avformat_close_input(&ifmt);

//     std::cout << "Done: " << opt.out_path << "\n";
//     return 0;
// }


// vp9_transcoder.cpp — FFmpeg + libvpx-vp9 with realtime progress (performance-first)
// #include <iostream>
// #include <string>
// #include <stdexcept>
// #include <cstring>
// #include <chrono>
// #include <algorithm>
// #include <cinttypes>

// extern "C" {
//     #include <libavformat/avformat.h>
//     #include <libavcodec/avcodec.h>
//     #include <libswscale/swscale.h>
//     #include <libavutil/imgutils.h>
//     #include <libavutil/opt.h>
// }

// struct Options {
//     std::string in_path;
//     std::string out_path;
//     int crf = 30;     // 4..63 (VP9). Smaller = better (slower).
//     int preset = 4;   // libvpx cpu-used (0 slow/better .. 8 fast)
//     int threads = 0;  // 0 = auto
//     int row_mt = 1;   // VP9 row-based multithreading
// };

// static inline double safe_div(double a, double b) { return (b > 1e-9) ? (a/b) : 0.0; }

// static void check(int rc, const char* msg) {
//     if (rc < 0) {
//         char err[256]; av_strerror(rc, err, sizeof(err));
//         throw std::runtime_error(std::string(msg) + ": " + err);
//     }
// }
// static AVRational make_q(int num, int den){ AVRational q{num, den}; return q; }

// static std::string human_bytes(double b){
//     char buf[64];
//     if (b >= 1024.0*1024.0)       std::snprintf(buf, sizeof(buf), "%.2f MB", b/(1024.0*1024.0));
//     else if (b >= 1024.0)         std::snprintf(buf, sizeof(buf), "%.1f KB", b/1024.0);
//     else                          std::snprintf(buf, sizeof(buf), "%.0f  B", b);
//     return std::string(buf);
// }
// static std::string human_rate(double bps){
//     char buf[64];
//     if (bps >= 1024.0*1024.0)     std::snprintf(buf, sizeof(buf), "%.2f MB/s", bps/(1024.0*1024.0));
//     else if (bps >= 1024.0)       std::snprintf(buf, sizeof(buf), "%.1f KB/s", bps/1024.0);
//     else                          std::snprintf(buf, sizeof(buf), "%.0f  B/s", bps);
//     return std::string(buf);
// }

// int main(int argc, char** argv) {
//     av_log_set_level(AV_LOG_INFO);

//     if (argc < 3) {
//         std::cerr << "Usage: " << argv[0]
//                   << " <input> <output.{mkv|mp4|webm}>"
//                   << " [--crf N] [--preset 0-8] [--threads N] [--row-mt 0|1]\n";
//         return 1;
//     }

//     Options opt;
//     opt.in_path  = argv[1];
//     opt.out_path = argv[2];
//     for (int i=3; i<argc; ++i) {
//         if (!strcmp(argv[i], "--crf")     && i+1<argc) opt.crf     = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--preset")  && i+1<argc) opt.preset  = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--threads") && i+1<argc) opt.threads = std::stoi(argv[++i]);
//         else if (!strcmp(argv[i], "--row-mt")  && i+1<argc) opt.row_mt  = std::stoi(argv[++i]);
//     }

//     AVFormatContext* ifmt = nullptr;
//     check(avformat_open_input(&ifmt, opt.in_path.c_str(), nullptr, nullptr), "open input");
//     check(avformat_find_stream_info(ifmt, nullptr), "find stream info");

//     const int v_idx = av_find_best_stream(ifmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
//     if (v_idx < 0) throw std::runtime_error("No video stream");
//     const int a_idx = av_find_best_stream(ifmt, AVMEDIA_TYPE_AUDIO, -1, v_idx, nullptr, 0); // may be <0

//     AVStream* in_vst = ifmt->streams[v_idx];
//     const AVCodec* vdec = avcodec_find_decoder(in_vst->codecpar->codec_id);
//     if (!vdec) throw std::runtime_error("Decoder not found");
//     AVCodecContext* vdec_ctx = avcodec_alloc_context3(vdec);
//     if (!vdec_ctx) throw std::runtime_error("alloc vdec ctx failed");
//     check(avcodec_parameters_to_context(vdec_ctx, in_vst->codecpar), "copy dec params");
//     check(avcodec_open2(vdec_ctx, vdec, nullptr), "open decoder");

//     // Input duration in seconds (0 if unknown)
//     const double in_dur = (ifmt->duration > 0) ? (ifmt->duration / (double)AV_TIME_BASE) : 0.0;

//     // Output context: auto by extension
//     AVFormatContext* ofmt = nullptr;
//     check(avformat_alloc_output_context2(&ofmt, nullptr, nullptr, opt.out_path.c_str()), "alloc output");

//     // Video encoder: libvpx-vp9
//     const AVCodec* venc = avcodec_find_encoder_by_name("libvpx-vp9");
//     if (!venc) throw std::runtime_error("libvpx-vp9 encoder not found (FFmpeg must have --enable-libvpx)");

//     AVStream* out_vst = avformat_new_stream(ofmt, nullptr);
//     if (!out_vst) throw std::runtime_error("new video stream failed");

//     AVCodecContext* venc_ctx = avcodec_alloc_context3(venc);
//     if (!venc_ctx) throw std::runtime_error("alloc venc ctx failed");

//     // Basic params
//     venc_ctx->width   = vdec_ctx->width;
//     venc_ctx->height  = vdec_ctx->height;
//     venc_ctx->pix_fmt = AV_PIX_FMT_YUV420P;

//     // Framerate/time_base
//     AVRational src_fr = in_vst->avg_frame_rate.num && in_vst->avg_frame_rate.den
//                         ? in_vst->avg_frame_rate
//                         : av_guess_frame_rate(ifmt, in_vst, nullptr);
//     if (!src_fr.num || !src_fr.den) src_fr = make_q(25,1);
//     venc_ctx->time_base = av_inv_q(src_fr);

//     // Rate control: CRF
//     AVDictionary* enc_opts = nullptr;
//     av_dict_set(&enc_opts, "b", "0", 0); // constant quality (b:v=0)
//     char crf_str[16];  std::snprintf(crf_str, sizeof(crf_str), "%d", opt.crf);
//     av_dict_set(&enc_opts, "crf", crf_str, 0);
//     char cpu_used[8];  std::snprintf(cpu_used, sizeof(cpu_used), "%d", std::min(std::max(opt.preset,0),8));
//     av_dict_set(&enc_opts, "cpu-used", cpu_used, 0);
//     if (opt.row_mt) av_dict_set(&enc_opts, "row-mt", "1", 0);
//     if (opt.threads > 0) {
//         char th[8]; std::snprintf(th, sizeof(th), "%d", opt.threads);
//         av_dict_set(&enc_opts, "threads", th, 0);
//     }
//     av_opt_set(venc_ctx->priv_data, "lag-in-frames", "0", 0); // lower latency

//     if (ofmt->oformat->flags & AVFMT_GLOBALHEADER)
//         venc_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

//     check(avcodec_open2(venc_ctx, venc, &enc_opts), "open encoder");
//     av_dict_free(&enc_opts);

//     check(avcodec_parameters_from_context(out_vst->codecpar, venc_ctx), "copy enc params");
//     out_vst->time_base = venc_ctx->time_base;

//     // Audio: stream copy (ingat: WebM butuh Opus/Vorbis)
//     AVStream* out_ast = nullptr;
//     AVStream* in_ast  = nullptr;
//     if (a_idx >= 0) {
//         in_ast = ifmt->streams[a_idx];
//         out_ast = avformat_new_stream(ofmt, nullptr);
//         if (!out_ast) throw std::runtime_error("new audio stream failed");
//         check(avcodec_parameters_copy(out_ast->codecpar, in_ast->codecpar), "copy audio params");
//         out_ast->codecpar->codec_tag = 0;
//         out_ast->time_base = in_ast->time_base.num && in_ast->time_base.den ? in_ast->time_base : make_q(1,48000);
//     }

//     // Open IO + header
//     if (!(ofmt->oformat->flags & AVFMT_NOFILE))
//         check(avio_open(&ofmt->pb, opt.out_path.c_str(), AVIO_FLAG_WRITE), "avio_open");
//     check(avformat_write_header(ofmt, nullptr), "write header");

//     // Info
//     fprintf(stderr, "Container=%s | crf=%d cpu-used=%d row-mt=%d threads=%d\n",
//             ofmt->oformat->name, opt.crf, std::min(std::max(opt.preset,0),8), opt.row_mt, opt.threads);

//     // Scaling if needed
//     SwsContext* sws = nullptr;
//     AVFrame* sws_frame = nullptr;
//     auto alloc_frame = [](int w, int h, AVPixelFormat fmt)->AVFrame*{
//         AVFrame* f = av_frame_alloc();
//         f->format = fmt; f->width = w; f->height = h;
//         if (av_frame_get_buffer(f, 32) < 0) return (AVFrame*)nullptr;
//         return f;
//     };

//     AVPacket* ipkt = av_packet_alloc();
//     AVFrame*  vfrm = av_frame_alloc();
//     AVPacket* opkt = av_packet_alloc();

//     // ==== PROGRESS STATE ====
//     auto     t0 = std::chrono::steady_clock::now();
//     auto t_last = t0;
//     uint64_t bytes_sum  = 0;   // akumulator ukuran paket (V+A)
//     uint64_t out_bytes  = 0;   // total tertulis (max(bytes_sum, avio_tell))
//     uint64_t enc_frames = 0;   // frame video encoded (FPS)
//     int64_t  last_dec_ts = 0;  // TS sisi decode (input time_base)

//     auto update_bytes = [&](size_t add){
//         bytes_sum += add;
//         uint64_t told = 0;
//         if (ofmt->pb) {
//             int64_t pos = avio_tell(ofmt->pb);
//             if (pos > 0) told = (uint64_t)pos;
//         }
//         out_bytes = std::max(bytes_sum, told);
//     };

//     // Main loop
//     while (av_read_frame(ifmt, ipkt) >= 0) {
//         if (ipkt->stream_index == v_idx) {
//             check(avcodec_send_packet(vdec_ctx, ipkt), "send pkt to decoder");
//             av_packet_unref(ipkt);

//             while (true) {
//                 int rr = avcodec_receive_frame(vdec_ctx, vfrm);
//                 if (rr == AVERROR(EAGAIN) || rr == AVERROR_EOF) break;
//                 check(rr, "receive frame");

//                 // progress waktu pakai TS decode (stabil)
//                 int64_t bef = (vfrm->best_effort_timestamp != AV_NOPTS_VALUE)
//                                 ? vfrm->best_effort_timestamp
//                                 : (vfrm->pts != AV_NOPTS_VALUE ? vfrm->pts : last_dec_ts);
//                 last_dec_ts = bef;

//                 // convert jika perlu
//                 if (vfrm->format != AV_PIX_FMT_YUV420P) {
//                     if (!sws) {
//                         sws = sws_getContext(vdec_ctx->width, vdec_ctx->height, (AVPixelFormat)vfrm->format,
//                                              venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P,
//                                              SWS_BILINEAR, nullptr, nullptr, nullptr);
//                         if (!sws) throw std::runtime_error("sws_getContext failed");
//                         sws_frame = alloc_frame(venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P);
//                         if (!sws_frame) throw std::runtime_error("alloc sws_frame failed");
//                     }
//                     check(sws_scale_frame(sws, sws_frame, vfrm), "sws_scale_frame");
//                     sws_frame->pts = av_rescale_q(bef, in_vst->time_base, venc_ctx->time_base);
//                     check(avcodec_send_frame(venc_ctx, sws_frame), "send frame to encoder");
//                 } else {
//                     vfrm->pts = av_rescale_q(bef, in_vst->time_base, venc_ctx->time_base);
//                     check(avcodec_send_frame(venc_ctx, vfrm), "send frame to encoder");
//                 }

//                 while (true) {
//                     int er = avcodec_receive_packet(venc_ctx, opkt);
//                     if (er == AVERROR(EAGAIN) || er == AVERROR_EOF) break;
//                     check(er, "receive enc pkt");

//                     av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//                     opkt->stream_index = out_vst->index;
//                     check(av_interleaved_write_frame(ofmt, opkt), "write video packet");

//                     enc_frames++;
//                     update_bytes(opkt->size);

//                     // print progress tiap ~100 ms
//                     auto now = std::chrono::steady_clock::now();
//                     if (std::chrono::duration<double, std::milli>(now - t_last).count() >= 100.0) {
//                         const double elapsed = std::chrono::duration<double>(now - t0).count();
//                         const double processed_sec = av_q2d(in_vst->time_base) * (double)last_dec_ts;
//                         const double speedX = safe_div(processed_sec, elapsed);
//                         const double fps    = safe_div((double)enc_frames, elapsed);
//                         const double rateB  = safe_div((double)out_bytes, elapsed);
//                         const double percent= (in_dur > 0.0) ? std::min(100.0, safe_div(processed_sec, in_dur)*100.0) : 0.0;
//                         const double eta    = (speedX > 0.0 && in_dur > 0.0) ? (in_dur - processed_sec) / speedX : 0.0;

//                         fprintf(stderr, "\r[%.1f%%] %.1f fps | %.2fx | %s | out %s | ETA %.0fs   ",
//                                 percent, fps, speedX,
//                                 human_rate(rateB).c_str(), human_bytes((double)out_bytes).c_str(), eta);
//                         fflush(stderr);
//                         t_last = now;
//                     }

//                     av_packet_unref(opkt);
//                 }
//                 av_frame_unref(vfrm);
//             }
//         } else if (a_idx >= 0 && ipkt->stream_index == a_idx && out_ast) {
//             // audio copy
//             av_packet_rescale_ts(ipkt, in_ast->time_base, out_ast->time_base);
//             ipkt->stream_index = out_ast->index;
//             check(av_interleaved_write_frame(ofmt, ipkt), "write audio packet");
//             update_bytes(ipkt->size);
//             av_packet_unref(ipkt);
//         } else {
//             av_packet_unref(ipkt);
//         }
//     }

//     // Flush decoder
//     check(avcodec_send_packet(vdec_ctx, nullptr), "send flush to decoder");
//     while (true) {
//         int rr = avcodec_receive_frame(vdec_ctx, vfrm);
//         if (rr == AVERROR_EOF || rr == AVERROR(EAGAIN)) break;
//         check(rr, "receive frame (flush)");

//         int64_t bef = (vfrm->best_effort_timestamp != AV_NOPTS_VALUE)
//                         ? vfrm->best_effort_timestamp
//                         : (vfrm->pts != AV_NOPTS_VALUE ? vfrm->pts : last_dec_ts);
//         last_dec_ts = bef;

//         if (vfrm->format != AV_PIX_FMT_YUV420P) {
//             if (!sws) {
//                 sws = sws_getContext(vdec_ctx->width, vdec_ctx->height, (AVPixelFormat)vfrm->format,
//                                      venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P,
//                                      SWS_BILINEAR, nullptr, nullptr, nullptr);
//                 if (!sws) throw std::runtime_error("sws_getContext failed (flush)");
//                 sws_frame = alloc_frame(venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P);
//                 if (!sws_frame) throw std::runtime_error("alloc sws_frame failed (flush)");
//             }
//             check(sws_scale_frame(sws, sws_frame, vfrm), "sws_scale_frame (flush)");
//             sws_frame->pts = av_rescale_q(bef, in_vst->time_base, venc_ctx->time_base);
//             check(avcodec_send_frame(venc_ctx, sws_frame), "send frame (flush)");
//         } else {
//             vfrm->pts = av_rescale_q(bef, in_vst->time_base, venc_ctx->time_base);
//             check(avcodec_send_frame(venc_ctx, vfrm), "send frame (flush)");
//         }

//         while (true) {
//             int er = avcodec_receive_packet(venc_ctx, opkt);
//             if (er == AVERROR(EAGAIN) || er == AVERROR_EOF) break;
//             check(er, "receive enc pkt (flush)");
//             av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//             opkt->stream_index = out_vst->index;
//             check(av_interleaved_write_frame(ofmt, opkt), "write video packet (flush)");

//             enc_frames++;
//             update_bytes(opkt->size);
//             av_packet_unref(opkt);
//         }
//         av_frame_unref(vfrm);
//     }

//     // Flush encoder
//     check(avcodec_send_frame(venc_ctx, nullptr), "send null frame to encoder");
//     while (true) {
//         int er = avcodec_receive_packet(venc_ctx, opkt);
//         if (er == AVERROR_EOF || er == AVERROR(EAGAIN)) break;
//         check(er, "receive enc pkt (final)");
//         av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
//         opkt->stream_index = out_vst->index;
//         check(av_interleaved_write_frame(ofmt, opkt), "write final video packet");

//         enc_frames++;
//         update_bytes(opkt->size);
//         av_packet_unref(opkt);
//     }

//     check(av_write_trailer(ofmt), "write trailer");

//     // Final summary
//     auto t_end  = std::chrono::steady_clock::now();
//     double elapsed = std::chrono::duration<double>(t_end - t0).count();
//     double processed_sec = av_q2d(in_vst->time_base) * (double)last_dec_ts;
//     double speedX = safe_div(processed_sec, elapsed);
//     double fps    = safe_div((double)enc_frames, elapsed);
//     double rateB  = safe_div((double)out_bytes, elapsed);
//     double percent= (in_dur > 0.0) ? std::min(100.0, safe_div(processed_sec, in_dur)*100.0) : 100.0;

//     fprintf(stderr, "[%.1f%%] %.1f fps | %.2fx | %s | out %s | time %.2fs\n",
//             percent, fps, speedX, human_rate(rateB).c_str(), human_bytes((double)out_bytes).c_str(), elapsed);

//     if (!(ofmt->oformat->flags & AVFMT_NOFILE) && ofmt->pb) avio_closep(&ofmt->pb);

//     if (sws_frame) av_frame_free(&sws_frame);
//     if (sws) sws_freeContext(sws);
//     av_packet_free(&opkt);
//     av_frame_free(&vfrm);
//     av_packet_free(&ipkt);
//     avcodec_free_context(&venc_ctx);
//     avcodec_free_context(&vdec_ctx);
//     avformat_free_context(ofmt);
//     avformat_close_input(&ifmt);

//     std::cout << "Done: " << opt.out_path << "\n";
//     return 0;
// }

// vp9_transcoder.cpp — FFmpeg + libvpx-vp9 (progress realtime, performance-first)
#include <iostream>
#include <string>
#include <stdexcept>
#include <cstring>
#include <chrono>
#include <algorithm>
#include <cinttypes>

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
}

struct Options {
    std::string in_path;
    std::string out_path;
    int crf = 30;     // 4..63 (VP9). Kecil=lebih bagus (lebih lambat).
    int preset = 4;   // libvpx cpu-used (0 lambat/bagus .. 8 cepat)
    int threads = 0;  // 0 = auto
    int row_mt = 1;   // VP9 row-based multithreading
};

static inline double safe_div(double a, double b) { return (b > 1e-9) ? (a/b) : 0.0; }
static void check(int rc, const char* msg) {
    if (rc < 0) { char err[256]; av_strerror(rc, err, sizeof(err));
        throw std::runtime_error(std::string(msg) + ": " + err); }
}
static AVRational make_q(int n, int d){ return AVRational{n, d}; }

static std::string human_bytes(double b){
    char buf[64];
    if (b >= 1024.0*1024.0)      std::snprintf(buf, sizeof(buf), "%.2f MB", b/(1024.0*1024.0));
    else if (b >= 1024.0)        std::snprintf(buf, sizeof(buf), "%.1f KB", b/1024.0);
    else                         std::snprintf(buf, sizeof(buf), "%.0f  B", b);
    return std::string(buf);
}
static std::string human_rate(double bps){
    char buf[64];
    if (bps >= 1024.0*1024.0)    std::snprintf(buf, sizeof(buf), "%.2f MB/s", bps/(1024.0*1024.0));
    else if (bps >= 1024.0)      std::snprintf(buf, sizeof(buf), "%.1f KB/s", bps/1024.0);
    else                         std::snprintf(buf, sizeof(buf), "%.0f  B/s", bps);
    return std::string(buf);
}

int main(int argc, char** argv) {
    av_log_set_level(AV_LOG_INFO);

    if (argc < 3) {
        std::cerr << "Usage: " << argv[0]
                  << " <input> <output.{mkv|mp4|webm}>"
                  << " [--crf N] [--preset 0-8] [--threads N] [--row-mt 0|1]\n";
        return 1;
    }

    Options opt;
    opt.in_path  = argv[1];
    opt.out_path = argv[2];
    for (int i=3; i<argc; ++i) {
        if      (!strcmp(argv[i], "--crf")     && i+1<argc) opt.crf     = std::stoi(argv[++i]);
        else if (!strcmp(argv[i], "--preset")  && i+1<argc) opt.preset  = std::stoi(argv[++i]);
        else if (!strcmp(argv[i], "--threads") && i+1<argc) opt.threads = std::stoi(argv[++i]);
        else if (!strcmp(argv[i], "--row-mt")  && i+1<argc) opt.row_mt  = std::stoi(argv[++i]);
    }

    AVFormatContext* ifmt = nullptr;
    check(avformat_open_input(&ifmt, opt.in_path.c_str(), nullptr, nullptr), "open input");
    check(avformat_find_stream_info(ifmt, nullptr), "find stream info");

    const int v_idx = av_find_best_stream(ifmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (v_idx < 0) throw std::runtime_error("No video stream");
    const int a_idx = av_find_best_stream(ifmt, AVMEDIA_TYPE_AUDIO, -1, v_idx, nullptr, 0); // boleh <0

    AVStream* in_vst = ifmt->streams[v_idx];
    const AVCodec* vdec = avcodec_find_decoder(in_vst->codecpar->codec_id);
    if (!vdec) throw std::runtime_error("Decoder not found");
    AVCodecContext* vdec_ctx = avcodec_alloc_context3(vdec);
    if (!vdec_ctx) throw std::runtime_error("alloc vdec ctx failed");
    check(avcodec_parameters_to_context(vdec_ctx, in_vst->codecpar), "copy dec params");
    check(avcodec_open2(vdec_ctx, vdec, nullptr), "open decoder");

    const double in_dur = (ifmt->duration > 0) ? (ifmt->duration / (double)AV_TIME_BASE) : 0.0;

    AVFormatContext* ofmt = nullptr; // auto container dari ekstensi out_path
    check(avformat_alloc_output_context2(&ofmt, nullptr, nullptr, opt.out_path.c_str()), "alloc output");

    const AVCodec* venc = avcodec_find_encoder_by_name("libvpx-vp9");
    if (!venc) throw std::runtime_error("libvpx-vp9 encoder not found (FFmpeg must have --enable-libvpx)");

    AVStream* out_vst = avformat_new_stream(ofmt, nullptr);
    if (!out_vst) throw std::runtime_error("new video stream failed");
    AVCodecContext* venc_ctx = avcodec_alloc_context3(venc);
    if (!venc_ctx) throw std::runtime_error("alloc venc ctx failed");

    venc_ctx->width   = vdec_ctx->width;
    venc_ctx->height  = vdec_ctx->height;
    venc_ctx->pix_fmt = AV_PIX_FMT_YUV420P;

    AVRational src_fr = in_vst->avg_frame_rate.num && in_vst->avg_frame_rate.den
                        ? in_vst->avg_frame_rate
                        : av_guess_frame_rate(ifmt, in_vst, nullptr);
    if (!src_fr.num || !src_fr.den) src_fr = make_q(25,1);
    venc_ctx->time_base = av_inv_q(src_fr);

    AVDictionary* enc_opts = nullptr;
    av_dict_set(&enc_opts, "b", "0", 0); // constant quality (b:v=0)
    char crf_str[16];  std::snprintf(crf_str, sizeof(crf_str), "%d", opt.crf);
    av_dict_set(&enc_opts, "crf", crf_str, 0);
    char cpu_used[8];  std::snprintf(cpu_used, sizeof(cpu_used), "%d", std::min(std::max(opt.preset,0),8));
    av_dict_set(&enc_opts, "cpu-used", cpu_used, 0);
    if (opt.row_mt) av_dict_set(&enc_opts, "row-mt", "1", 0);
    if (opt.threads > 0) {
        char th[8]; std::snprintf(th, sizeof(th), "%d", opt.threads);
        av_dict_set(&enc_opts, "threads", th, 0);
    }
    av_opt_set(venc_ctx->priv_data, "lag-in-frames", "0", 0); // low latency

    if (ofmt->oformat->flags & AVFMT_GLOBALHEADER)
        venc_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

    check(avcodec_open2(venc_ctx, venc, &enc_opts), "open encoder");
    av_dict_free(&enc_opts);

    check(avcodec_parameters_from_context(out_vst->codecpar, venc_ctx), "copy enc params");
    out_vst->time_base = venc_ctx->time_base;

    AVStream* out_ast = nullptr;
    AVStream* in_ast  = nullptr;
    if (a_idx >= 0) {
        in_ast  = ifmt->streams[a_idx];
        out_ast = avformat_new_stream(ofmt, nullptr);
        if (!out_ast) throw std::runtime_error("new audio stream failed");
        check(avcodec_parameters_copy(out_ast->codecpar, in_ast->codecpar), "copy audio params");
        out_ast->codecpar->codec_tag = 0;
        out_ast->time_base = in_ast->time_base.num && in_ast->time_base.den ? in_ast->time_base : make_q(1,48000);
    }

    if (!(ofmt->oformat->flags & AVFMT_NOFILE))
        check(avio_open(&ofmt->pb, opt.out_path.c_str(), AVIO_FLAG_WRITE), "avio_open");
    check(avformat_write_header(ofmt, nullptr), "write header");

    fprintf(stderr, "Container=%s | crf=%d cpu-used=%d row-mt=%d threads=%d\n",
            ofmt->oformat->name, opt.crf, std::min(std::max(opt.preset,0),8), opt.row_mt, opt.threads);

    // --- Scaling jika perlu ---
    SwsContext* sws = nullptr;
    AVFrame* sws_frame = nullptr;
    auto alloc_frame = [](int w, int h, AVPixelFormat fmt)->AVFrame*{
        AVFrame* f = av_frame_alloc(); f->format=fmt; f->width=w; f->height=h;
        if (av_frame_get_buffer(f, 32) < 0) return (AVFrame*)nullptr;
        return f;
    };

    AVPacket* ipkt = av_packet_alloc();
    AVFrame*  vfrm = av_frame_alloc();
    AVPacket* opkt = av_packet_alloc();

    // ==== PROGRESS STATE ====
    auto     t0 = std::chrono::steady_clock::now();
    auto t_last = t0;
    const double PRINT_MS = 500.0;        // interval print progress (ms)
    uint64_t bytes_sum  = 0;              // akumulator ukuran paket (V+A)
    uint64_t out_bytes  = 0;              // max(bytes_sum, avio_tell)
    uint64_t enc_frames = 0;              // total frame video ter-encode
    int64_t  last_dec_ts = 0;             // TS sisi decode (input time_base)

    auto update_bytes = [&](size_t add){
        bytes_sum += add;
        uint64_t told = 0;
        if (ofmt->pb) {
            int64_t pos = avio_tell(ofmt->pb);
            if (pos > 0) told = (uint64_t)pos;
        }
        out_bytes = std::max(bytes_sum, told);
    };

    // ---------------- Main loop ----------------
    while (av_read_frame(ifmt, ipkt) >= 0) {
        if (ipkt->stream_index == v_idx) {
            check(avcodec_send_packet(vdec_ctx, ipkt), "send pkt to decoder");
            av_packet_unref(ipkt);

            while (true) {
                int rr = avcodec_receive_frame(vdec_ctx, vfrm);
                if (rr == AVERROR(EAGAIN) || rr == AVERROR_EOF) break;
                check(rr, "receive frame");

                int64_t bef = (vfrm->best_effort_timestamp != AV_NOPTS_VALUE)
                                ? vfrm->best_effort_timestamp
                                : (vfrm->pts != AV_NOPTS_VALUE ? vfrm->pts : last_dec_ts);
                last_dec_ts = bef;

                if (vfrm->format != AV_PIX_FMT_YUV420P) {
                    if (!sws) {
                        sws = sws_getContext(vdec_ctx->width, vdec_ctx->height, (AVPixelFormat)vfrm->format,
                                             venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P,
                                             SWS_BILINEAR, nullptr, nullptr, nullptr);
                        if (!sws) throw std::runtime_error("sws_getContext failed");
                        sws_frame = alloc_frame(venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P);
                        if (!sws_frame) throw std::runtime_error("alloc sws_frame failed");
                    }
                    check(sws_scale_frame(sws, sws_frame, vfrm), "sws_scale_frame");
                    sws_frame->pts = av_rescale_q(bef, in_vst->time_base, venc_ctx->time_base);
                    check(avcodec_send_frame(venc_ctx, sws_frame), "send frame to encoder");
                } else {
                    vfrm->pts = av_rescale_q(bef, in_vst->time_base, venc_ctx->time_base);
                    check(avcodec_send_frame(venc_ctx, vfrm), "send frame to encoder");
                }

                while (true) {
                    int er = avcodec_receive_packet(venc_ctx, opkt);
                    if (er == AVERROR(EAGAIN) || er == AVERROR_EOF) break;
                    check(er, "receive enc pkt");

                    av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
                    opkt->stream_index = out_vst->index;
                    check(av_interleaved_write_frame(ofmt, opkt), "write video packet");

                    enc_frames++;
                    update_bytes(opkt->size);

                    auto now = std::chrono::steady_clock::now();
                    if (std::chrono::duration<double, std::milli>(now - t_last).count() >= PRINT_MS) {
                        const double elapsed = std::chrono::duration<double>(now - t0).count();
                        const double processed_sec = av_q2d(in_vst->time_base) * (double)last_dec_ts;
                        const double speedX = safe_div(processed_sec, elapsed);
                        const double fps    = safe_div((double)enc_frames, elapsed);
                        const double rateB  = safe_div((double)out_bytes, elapsed);
                        const double percent= (in_dur > 0.0) ? std::min(100.0, safe_div(processed_sec, in_dur)*100.0) : 0.0;
                        const double eta    = (speedX > 0.0 && in_dur > 0.0) ? (in_dur - processed_sec) / speedX : 0.0;

                        fprintf(stderr, "\r[%.1f%%] %.1f fps | %.2fx | %s | out %s | ETA %.0fs   ",
                                percent, fps, speedX,
                                human_rate(rateB).c_str(), human_bytes((double)out_bytes).c_str(), eta);
                        fflush(stderr);
                        t_last = now;
                    }

                    av_packet_unref(opkt);
                }
                av_frame_unref(vfrm);
            }
        } else if (a_idx >= 0 && ipkt->stream_index == a_idx && out_ast) {
            av_packet_rescale_ts(ipkt, in_ast->time_base, out_ast->time_base);
            ipkt->stream_index = out_ast->index;
            check(av_interleaved_write_frame(ofmt, ipkt), "write audio packet");
            update_bytes(ipkt->size);
            av_packet_unref(ipkt);
        } else {
            av_packet_unref(ipkt);
        }
    }

    // ---- Flush decoder ----
    check(avcodec_send_packet(vdec_ctx, nullptr), "send flush to decoder");
    while (true) {
        int rr = avcodec_receive_frame(vdec_ctx, vfrm);
        if (rr == AVERROR_EOF || rr == AVERROR(EAGAIN)) break;
        check(rr, "receive frame (flush)");

        int64_t bef = (vfrm->best_effort_timestamp != AV_NOPTS_VALUE)
                        ? vfrm->best_effort_timestamp
                        : (vfrm->pts != AV_NOPTS_VALUE ? vfrm->pts : last_dec_ts);
        last_dec_ts = bef;

        if (vfrm->format != AV_PIX_FMT_YUV420P) {
            if (!sws) {
                sws = sws_getContext(vdec_ctx->width, vdec_ctx->height, (AVPixelFormat)vfrm->format,
                                     venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P,
                                     SWS_BILINEAR, nullptr, nullptr, nullptr);
                if (!sws) throw std::runtime_error("sws_getContext failed (flush)");
                sws_frame = alloc_frame(venc_ctx->width, venc_ctx->height, AV_PIX_FMT_YUV420P);
                if (!sws_frame) throw std::runtime_error("alloc sws_frame failed (flush)");
            }
            check(sws_scale_frame(sws, sws_frame, vfrm), "sws_scale_frame (flush)");
            sws_frame->pts = av_rescale_q(bef, in_vst->time_base, venc_ctx->time_base);
            check(avcodec_send_frame(venc_ctx, sws_frame), "send frame (flush)");
        } else {
            vfrm->pts = av_rescale_q(bef, in_vst->time_base, venc_ctx->time_base);
            check(avcodec_send_frame(venc_ctx, vfrm), "send frame (flush)");
        }

        while (true) {
            int er = avcodec_receive_packet(venc_ctx, opkt);
            if (er == AVERROR(EAGAIN) || er == AVERROR_EOF) break;
            check(er, "receive enc pkt (flush)");
            av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
            opkt->stream_index = out_vst->index;
            check(av_interleaved_write_frame(ofmt, opkt), "write video packet (flush)");

            enc_frames++;
            update_bytes(opkt->size);
            av_packet_unref(opkt);
        }
        av_frame_unref(vfrm);
    }

    // ---- Flush encoder ----
    check(avcodec_send_frame(venc_ctx, nullptr), "send null frame to encoder");
    while (true) {
        int er = avcodec_receive_packet(venc_ctx, opkt);
        if (er == AVERROR_EOF || er == AVERROR(EAGAIN)) break;
        check(er, "receive enc pkt (final)");
        av_packet_rescale_ts(opkt, venc_ctx->time_base, out_vst->time_base);
        opkt->stream_index = out_vst->index;
        check(av_interleaved_write_frame(ofmt, opkt), "write final video packet");

        enc_frames++;
        update_bytes(opkt->size);
        av_packet_unref(opkt);
    }

    check(av_write_trailer(ofmt), "write trailer");

    // Ringkasan
    auto t_end  = std::chrono::steady_clock::now();
    double elapsed = std::chrono::duration<double>(t_end - t0).count();
    double processed_sec = av_q2d(in_vst->time_base) * (double)last_dec_ts;
    double speedX = safe_div(processed_sec, elapsed);
    double fps    = safe_div((double)enc_frames, elapsed);
    double rateB  = safe_div((double)out_bytes, elapsed);
    double percent= (in_dur > 0.0) ? std::min(100.0, safe_div(processed_sec, in_dur)*100.0) : 100.0;

    fprintf(stderr, "[%.1f%%] %.1f fps | %.2fx | %s | out %s | time %.2fs\n",
            percent, fps, speedX, human_rate(rateB).c_str(), human_bytes((double)out_bytes).c_str(), elapsed);

    if (!(ofmt->oformat->flags & AVFMT_NOFILE) && ofmt->pb) avio_closep(&ofmt->pb);

    if (sws_frame) av_frame_free(&sws_frame);
    if (sws) sws_freeContext(sws);
    av_packet_free(&opkt);
    av_frame_free(&vfrm);
    av_packet_free(&ipkt);
    avcodec_free_context(&venc_ctx);
    avcodec_free_context(&vdec_ctx);
    avformat_free_context(ofmt);
    avformat_close_input(&ifmt);

    std::cout << "Done: " << opt.out_path << "\n";
    return 0;
}
