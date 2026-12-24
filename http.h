#pragma once
#include <functional>
#include <memory>
#include <string>
#include <string_view>

struct IHttp {
	virtual ~IHttp() {}
	virtual std::string get(std::string_view url) = 0;
	virtual std::string getToFile(std::string_view url, FILE* file, std::function<void(unsigned int)> fileposfunc) = 0;
};

std::unique_ptr<IHttp> createHttp();
