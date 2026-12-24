#pragma once
#include <filesystem>
#include <map>
#include <string>
#include <vector>

struct video_playlist {
	std::string url;
	std::vector<std::string> files;
};

struct video_meta {
	std::filesystem::path base_url;
	std::map<std::string, std::string> uri;
	std::map<std::string, video_playlist> subtitle_uri;
	std::map<unsigned int, video_playlist> playlists;
	std::map<std::string, video_playlist> audio;
};

std::string decrypt_uri(const std::string& encrypted_uri);