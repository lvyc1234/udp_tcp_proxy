#ifndef __LOGGER_H__
#define __LOGGER_H__

#include <log4cplus/log4cplus.h>

enum LogLevel
{
    OFF_LOG_LEVEL   = -1,
    TRACE_LOG_LEVEL = 0,
    DEBUG_LOG_LEVEL = 1,
    INFO_LOG_LEVEL  = 2,
    WARN_LOG_LEVEL  = 3,
    ERROR_LOG_LEVEL = 4,
    FATAL_LOG_LEVEL = 5,
};

// #define LOG_TRACE(format, ...) LOG4CPLUS_TRACE_FMT(LogHelper::ProxyLogger, format, ##__VA_ARGS__)
// #define LOG_DEBUG(format, ...) LOG4CPLUS_DEBUG_FMT(LogHelper::ProxyLogger, format, ##__VA_ARGS__)
// #define LOG_INFO(format, ...) LOG4CPLUS_INFO_FMT(LogHelper::ProxyLogger, format, ##__VA_ARGS__)
// #define LOG_WARN(format, ...) LOG4CPLUS_WARN_FMT(LogHelper::ProxyLogger, format, ##__VA_ARGS__)
// #define LOG_ERROR(format, ...) LOG4CPLUS_ERROR_FMT(LogHelper::ProxyLogger, format, ##__VA_ARGS__)
// #define LOG_FATAL(format, ...) LOG4CPLUS_FATAL_FMT(LogHelper::ProxyLogger, format, ##__VA_ARGS__)

#define LOG_TRACE(...) LOG4CPLUS_TRACE(LogHelper::ProxyLogger, __VA_ARGS__)
#define LOG_DEBUG(...) LOG4CPLUS_DEBUG(LogHelper::ProxyLogger, __VA_ARGS__)
#define LOG_INFO(...) LOG4CPLUS_INFO(LogHelper::ProxyLogger, __VA_ARGS__)
#define LOG_WARN(...) LOG4CPLUS_WARN(LogHelper::ProxyLogger, __VA_ARGS__)
#define LOG_ERROR(...) LOG4CPLUS_ERROR(LogHelper::ProxyLogger, __VA_ARGS__)
#define LOG_FATAL(...) LOG4CPLUS_FATAL(LogHelper::ProxyLogger, __VA_ARGS__)

#define LOG_LYC_TRACE(...) LOG4CPLUS_TRACE(LogHelper::ProxyLogger, __VA_ARGS__)
#define LOG_LYC_DEBUG(...) LOG4CPLUS_DEBUG(LogHelper::ProxyLogger, __VA_ARGS__)
#define LOG_LYC_INFO(...) LOG4CPLUS_INFO(LogHelper::ProxyLogger, __VA_ARGS__)

// suggest closing unicode
#ifdef UNICODE
#    include <codecvt>
#    include <locale>
#    include <string>
// from std::string auto transformation std::wstring
inline std::wostream& operator<<(std::wostream& os, const std::string& str)
{
    if (str.empty())
        return os;
    static thread_local std::wstring_convert<std::codecvt_utf8_utf16<wchar_t>> converter;
    os << converter.from_bytes(str);
    return os;
}
#endif

#include <codecvt>
#include <log4cplus/tstring.h>
class LogHelper
{
public:
    LogHelper(){};

private:
    // Convert log4cplus::tstring -> UTF-8 std::string
    inline static std::string tstring_to_utf8(const log4cplus::tstring& s)
    {
#ifdef UNICODE // typical macro indicating wide-character build
        // Use codecvt_utf8<wchar_t> so it works if wchar_t is 2 bytes (Windows) or 4 bytes (Linux)
        std::wstring_convert<std::codecvt_utf8<wchar_t>, wchar_t> conv;
        return conv.to_bytes(s);
#else
        // tstring is narrow (std::string) in non-UNICODE builds -> assume it's already UTF-8
        return s;
#endif
    }

    // Convert UTF-8 std::string -> log4cplus::tstring
    inline static log4cplus::tstring utf8_to_tstring(const std::string& s)
    {
#ifdef UNICODE
        std::wstring_convert<std::codecvt_utf8<wchar_t>, wchar_t> conv;
        return conv.from_bytes(s);
#else
        return s;
#endif
    }

public:
    static void Init(log4cplus::Logger* logger, std::string _filename, long filesize, int file_num);
    static void Init2Console(log4cplus::Logger* logger);
    static void SetLogLevel(log4cplus::Logger* logger, log4cplus::LogLevel level);

    static log4cplus::Logger ProxyLoggerConsole;
    static log4cplus::Logger ProxyLogger;
};

#endif // __LOGGER_H__