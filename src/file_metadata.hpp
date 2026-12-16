#pragma once
#include "file_utils.hpp"
#include <chrono>
#include <ctime>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <map>
#include <string>
// Local metadata is outside the guest filesystem so list/read cannot expose it.
namespace FileMetadata {
using Times=std::map<std::string,std::int64_t>;
inline std::filesystem::path database(const std::filesystem::path& root){auto p=root.lexically_normal();if(p.filename().empty())p=p.parent_path();return p.parent_path()/(p.filename().string()+".creation-times");}
inline std::string key(const std::filesystem::path& root,const std::filesystem::path& path){return std::filesystem::relative(path,root).generic_string();}
inline Times load(const std::filesystem::path& root){Times out;std::ifstream f(database(root));std::string k;std::int64_t t;while(f>>std::quoted(k)>>t)out[k]=t;return out;}
inline bool save(const std::filesystem::path& root,const Times& times){std::ofstream f(database(root),std::ios::trunc);for(const auto& [k,t]:times)f<<std::quoted(k)<<' '<<t<<'\n';return bool(f);}
inline std::int64_t now(){return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
inline std::int64_t fallback(const std::filesystem::path& path){std::error_code ec;auto t=std::filesystem::last_write_time(path,ec);return ec?now():std::chrono::duration_cast<std::chrono::seconds>(std::chrono::file_clock::to_sys(t).time_since_epoch()).count();}
inline std::int64_t creation(const std::filesystem::path& root,const std::filesystem::path& path){auto times=load(root);auto k=key(root,path);auto it=times.find(k);if(it!=times.end())return it->second;auto t=fallback(path);times[k]=t;save(root,times);return t;}
inline bool write(const std::filesystem::path& root,const std::filesystem::path& path,const std::string& data){auto times=load(root);auto k=key(root,path);std::error_code ec;bool exists=std::filesystem::is_regular_file(path,ec);auto it=times.find(k);auto t=exists?(it==times.end()?fallback(path):it->second):now();if(!WriteTextFile(path,data))return false;times[k]=t;save(root,times);return true;}
inline void removed(const std::filesystem::path& root,const std::filesystem::path& path){auto times=load(root);if(times.erase(key(root,path)))save(root,times);}
}
