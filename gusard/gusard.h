#pragma once
#include <string>
#include <unordered_map>
#include <shared_mutex>
#include <chrono>
#include <optional>
#include <thread>
#include <atomic>
#include <iostream>

#include <filesystem>
#include <sstream>
#include <fstream>
#include <random>

#include "sessions.h"

#include "civet/civetweb.h"
#include "nlohmann/json.hpp"
#include "nano/nanodbc.h"

using json = nlohmann::json;
namespace fs = std::filesystem;
struct tsentry
{
	const char* path;
	int(*ptr)(struct mg_connection*, void*);
};

struct measure
{
	uint64_t sid;
	float lon;
	float lat;
	uint8_t batt;
	uint8_t rad_type;
	float der;
	float dose;
	uint32_t acc_time;
	uint8_t state;
	uint8_t alarm_trigger;
	uint8_t units;
};
extern std::vector<measure> m_measures;
inline bool operator==(const measure& m0, const measure& m1)
{
	constexpr float EPSILON = 1e-5f;
	return std::abs(m0.lon - m1.lon) < EPSILON &&
		std::abs(m0.lat - m1.lat) < EPSILON &&
		m0.rad_type == m1.rad_type;
		
}

extern tsentry epoint[];
extern int epoint_count;
extern std::string path;
extern std::string ssl_path;
extern std::string webroot;
extern std::string ports;
extern std::string dsn;

