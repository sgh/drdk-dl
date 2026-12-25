#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <print>
#include <random>
#include <string>
#include <thread>

#include "drdk-dl.h"
#include "http.h"

#ifdef __WIN32
#include <QCoreApplication>
#endif

std::atomic<bool> g_stop{false};

FILE* open_fifo(const char* path) {
	while (!g_stop) {
		int fd = open(path, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd >= 0) {
			fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);  // blocking writes again
			return fdopen(fd, "w");
		}
		if (errno != ENXIO)  // ENXIO = no reader yet
			return nullptr;
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
	}
	return nullptr;
}

void fetch_url(IHttp& http, std::string_view url) {
	FILE* targetfile;
	std::string targetfilename = std::filesystem::path(url).filename();

	printf("Saving to file: %s\n", targetfilename.c_str());

	targetfile = fopen(targetfilename.c_str(), "w+");

	if (targetfile == NULL) {
		fprintf(stderr, "Error opening file.");
		return;
	}

	http.getToFile(url, targetfile, [](unsigned int kb) {
		printf("\r%u KB", kb);
		fflush(stdout);
	});
	fclose(targetfile);

	printf("\n");
}

void fetch_url_to_file(std::string_view url, std::string_view distination_file) {
	FILE* targetfile;
	std::string targetfilename(distination_file);

	// std::println("Saving to file: {}", targetfilename);

	targetfile = open_fifo(targetfilename.c_str());

	if (targetfile == NULL) {
		fprintf(stderr, "Error opening file.");
		return;
	}

	auto http = createHttp();
	http->getToFile(url, targetfile, [](unsigned int /*kb*/) {
		// std::printf("\r%u KB", kb);
		// fflush(stdout);
	});
	fclose(targetfile);

	// std::println();
}

void fetch_url_combine(IHttp& http, std::string_view targetfilename, std::span<std::string> url) {
	FILE* targetfile;

	std::println("Saving to file: {}", targetfilename);

	targetfile = fopen(std::string(targetfilename).c_str(), "w+");

	if (targetfile == NULL) {
		fprintf(stderr, "Error opening file.");
		return;
	}

	for (const auto& f : url) {
		// std::println("fetching: {}", f);
		http.getToFile(f, targetfile, [](unsigned int /*kb*/) {});
	}
	fclose(targetfile);
}

void expand_m3u8(video_playlist& vp) {
	auto http = createHttp();
	auto pagedata = http->get(vp.url);
	std::istringstream stream(pagedata);
	std::string buf2;
	while (getline(stream, buf2)) {
		std::string_view line = buf2;
		if (line.starts_with('#'))
			continue;

		std::filesystem::path p = vp.url;
		p.remove_filename();
		p.concat(line);
		vp.files.push_back(p.string());
	}
	vp.files.erase(std::unique(vp.files.begin(), vp.files.end()), vp.files.end());
}

void extract_playlist(struct video_meta& meta, std::string_view url, const std::string& page) {
	meta.base_url = url;
	meta.base_url.remove_filename();
	unsigned int bandwidth = 0;
	std::string buf;
	std::istringstream stream(page);
	while (getline(stream, buf)) {
		std::string_view line = buf;
		if (line.find("#EXT-X-STREAM-INF:") != std::string::npos) {
			size_t idx = line.find("BANDWIDTH");
			if (idx == std::string::npos)
				continue;
			int start_idx = line.find("=", idx + 1) + 1;
			int end_idx = line.find(",", idx + 1);
			std::from_chars(&line[start_idx], &line[end_idx], bandwidth);
			continue;
		}

		if (line.find("EXT-X-MEDIA:TYPE=SUBTITLES") != std::string::npos) {
			size_t start_idx = line.find("URI=\"");
			if (start_idx == std::string::npos)
				continue;
			start_idx += 5;
			int end_idx = line.find("\"", start_idx);
			auto rel_uri = line.substr(start_idx, end_idx - start_idx);
			const char* subtype_key = "NAME=\"";
			auto subtype_idx = line.find(subtype_key);

			if (subtype_idx != std::string::npos) {
				auto name = line;
				name.remove_prefix(subtype_idx);
				name.remove_prefix(name.find("\""));
				name.remove_prefix(1);
				name = name.substr(0, name.find("\""));
				std::filesystem::path p = meta.base_url;
				video_playlist vp;
				vp.url = p.concat(rel_uri).lexically_normal();
				if (vp.url.ends_with("m3u8")) {
					expand_m3u8(vp);
				}
				meta.subtitle_uri[std::string(name)] = vp;
			}
			continue;
		}

		if (line.find("EXT-X-MEDIA:TYPE=AUDIO") != std::string::npos) {
			size_t start_idx = line.find("URI=\"");
			if (start_idx == std::string::npos)
				continue;
			start_idx += 5;
			int end_idx = line.find("\"", start_idx);
			auto rel_uri = line.substr(start_idx, end_idx - start_idx);
			const char* subtype_key = "GROUP-ID=\"";
			auto subtype_idx = line.find(subtype_key);

			if (subtype_idx != std::string::npos) {
				auto name = line;
				name.remove_prefix(subtype_idx);
				name.remove_prefix(name.find("\""));
				name.remove_prefix(1);
				name = name.substr(0, name.find("\""));
				std::filesystem::path p = meta.base_url;
				video_playlist vp;
				vp.url = p.concat(rel_uri).lexically_normal();
				if (vp.url.ends_with("m3u8")) {
					expand_m3u8(vp);
				}
				meta.audio[std::string(name)] = vp;
			}
			continue;
		}

		if (bandwidth != 0) {
			std::filesystem::path p = meta.base_url;
			p = p.concat(line).lexically_normal();

			video_playlist vp;
			vp.url = p.string();
			expand_m3u8(vp);
			meta.playlists[bandwidth] = vp;
		}
		bandwidth = 0;
	}
}

void trim(std::string& s) {
	while (s.size() > 0 && s[s.size() - 1] == '\r')
		s.resize(s.size() - 1);
}

void my_handler(int s) {
	printf("Caught signal %d\n", s);
	g_stop = true;
}

std::string tempFilePath(std::string_view prefix) {
	static std::mt19937 gen{std::random_device{}()};
	static std::uniform_int_distribution<> dist{0, std::numeric_limits<uint8_t>::max()};
	std::string name;
	static constexpr auto num_bits = 128;  // i.e. long enough to avoid collisions (see UUID)
	for (auto i = 0; i < (num_bits / std::numeric_limits<uint8_t>::digits); ++i) {
		name += std::format("{:02x}", dist(gen));
	}
	return std::filesystem::temp_directory_path().string() + "/" + std::string(prefix) + "_" + name;
}

int main(int argc, const char* argv[]) {
#ifdef __WIN32
	QCoreApplication app(argc, argv);
#endif
	if (argc < 2) {
		fprintf(stderr, "Usage: drtv-dl <url>");
		return EXIT_FAILURE;
	}

	struct sigaction sigIntHandler;

	sigIntHandler.sa_handler = my_handler;
	sigemptyset(&sigIntHandler.sa_mask);
	sigIntHandler.sa_flags = 0;

	sigaction(SIGINT, &sigIntHandler, NULL);

	signal(SIGPIPE, SIG_IGN);

	std::string_view url = argv[1];
	auto http = createHttp();
	auto pagedata = http->get(url);

	struct video_meta meta;

	extract_playlist(meta, url, pagedata);
	if (meta.playlists.empty()) {
		fprintf(stderr, "No playlists found\n");
		return EXIT_FAILURE;
	}

	std::println("META");
	std::println("base_url {}", meta.base_url.string());
	for (const auto& [a, b] : meta.uri) {
		std::println("URI {} = {}", a, b);
	}
	for (const auto& [a, b] : meta.subtitle_uri) {
		std::println("subtitle {} = {}", a, b.url);
		// std::println("   {}", b.files);
	}
	for (const auto& [a, b] : meta.playlists) {
		std::println("playlist {} = {}", a, b.url);
		// std::println("   {}", b.files);
	}
	for (const auto& [a, b] : meta.audio) {
		std::println("audio {} = {}", a, b.url);
		// std::println("   {}", b.files);
	}

	auto video_it = meta.playlists.rbegin();
	const auto& videoToFetch = video_it->second;

	if (videoToFetch.files.size() > 1) {
		std::println(stderr, "Multiple video file segments are not supported yet.");
		exit(0);
	}

	auto audio_it = meta.audio.find("audio_high");
	if (audio_it == meta.audio.end())
		audio_it = meta.audio.find("audio_medium");
	if (audio_it == meta.audio.end())
		audio_it = meta.audio.find("audio_low");
	if (audio_it == meta.audio.end())
		audio_it = meta.audio.find("AUDIO");

	if (audio_it == meta.audio.end()) {
		std::println(stderr, "No audio selected");
		exit(0);
	}

	const auto& audioToFetch = audio_it->second;
	if (audioToFetch.files.size() > 1) {
		std::println(stderr, "Multiple audio file segments are not supported yet.");
		exit(0);
	}

	std::println("Selected audio: {}", audio_it->first);
	std::println("Selected video bitrate: {}", video_it->first);

	std::filesystem::path p(*videoToFetch.files.begin());
	auto outputFilename = p.filename().string();
	auto basename = p.filename().stem().string();
	auto ext = p.filename().extension().string();

	std::println("Basename: {}", basename);
	std::println("Extension: {}", ext);

	// exit(0);

	// Fetch subtitles
	if (!meta.subtitle_uri.empty()) {
		for (auto& [name, vp] : meta.subtitle_uri) {
			std::string srt_filename = basename + "." + name + ".srt";
			std::println("fetching subtiltes {}", name);
			fetch_url_combine(*http, srt_filename, vp.files);
			if (g_stop)
				break;
		}
	}

	auto videoFifoFile = tempFilePath("video");
	auto audioFifoFile = tempFilePath("audio");

	// Fetch video function
	auto fetch_video = [videoFifoFile](const video_playlist& playlist) {
		for (const auto& url : playlist.files) {
			std::println("fetching video {}", url);
			fetch_url_to_file(url, videoFifoFile);
		}
	};

	// Fetch audio function
	auto fetch_audio = [audioFifoFile](const video_playlist& playlist) {
		for (auto& url : playlist.files) {
			std::println("fetching audio {}", url);
			fetch_url_to_file(url, audioFifoFile);
		}
	};

	std::println("VideoFifo: ", videoFifoFile);
	std::println("AudioFifo: ", audioFifoFile);

	mkfifo(audioFifoFile.c_str(), 0666);
	mkfifo(videoFifoFile.c_str(), 0666);

	std::thread video_thread(fetch_video, videoToFetch);
	std::thread audio_thread(fetch_audio, audioToFetch);

	// TODO sanitize outputFilename to avoid command injection.
	auto ffmepgCommand = std::format("ffmpeg -i {} -i {}  -c copy {}", videoFifoFile, audioFifoFile, outputFilename);
	std::println("ffmpeg command: {}", ffmepgCommand);
	int status = 0;
	if (!g_stop)
		status = system(ffmepgCommand.c_str());
	g_stop = true;
	bool interrupted = WIFEXITED(status) && WEXITSTATUS(status) == 255;

	audio_thread.join();
	video_thread.join();

	std::filesystem::remove(videoFifoFile);
	std::filesystem::remove(audioFifoFile);

	if (interrupted)
		std::filesystem::remove(outputFilename);

	return 0;
}
