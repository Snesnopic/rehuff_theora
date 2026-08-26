// checks the library contract that main.cpp is not allowed to paper over:
// silence by default, no exit(), caller keeps ownership of the streams.

#include "rehuff_theora.hpp"

#include <cstdio>
#include <cstring>
#include <string>

namespace{

int failures=0;

void check(bool _ok,const char *_what){
  std::printf("%-46s %s\n",_what,_ok?"ok":"FAIL");
  if(!_ok)failures++;
}

std::string data_path(const char *_dir,const char *_name){
  std::string p(_dir);
  p+="/";
  p+=_name;
  return p;
}

// runs recompress on a corpus file and reports the status plus how many bytes
// the call wrote to the redirected stderr
rehuff_theora::Status run(const std::string &_in,const std::string &_out,
 const rehuff_theora::Options &_opts,long *_stderr_bytes){
  std::FILE *in=std::fopen(_in.c_str(),"rb");
  std::FILE *out=std::fopen(_out.c_str(),"wb");
  if(in==nullptr||out==nullptr){
    if(in!=nullptr)std::fclose(in);
    if(out!=nullptr)std::fclose(out);
    std::printf("cannot open %s or %s\n",_in.c_str(),_out.c_str());
    failures++;
    return rehuff_theora::Status::ok;
  }
  std::fflush(stderr);
  std::string errfile=_out+".err";
  std::FILE *redirected=std::freopen(errfile.c_str(),"w+",stderr);
  rehuff_theora::Status st=rehuff_theora::recompress(in,out,_opts);
  std::fflush(stderr);
  *_stderr_bytes=redirected==nullptr?-1:std::ftell(redirected);
  // the streams must still be usable, the library does not own them
  if(std::fseek(in,0,SEEK_SET)!=0||std::ferror(out)){
    std::printf("recompress left the caller's streams unusable\n");
    failures++;
  }
  std::fclose(in);
  std::fclose(out);
  return st;
}

long file_size(const std::string &_path){
  std::FILE *f=std::fopen(_path.c_str(),"rb");
  if(f==nullptr)return -1;
  std::fseek(f,0,SEEK_END);
  long n=std::ftell(f);
  std::fclose(f);
  return n;
}

}

int main(int _argc,char **_argv){
  const char *dir=_argc>1?_argv[1]:"tests/data";
  const char *tmp=_argc>2?_argv[2]:".";

  check(rehuff_theora::version()!=nullptr
   &&std::strlen(rehuff_theora::version())>0,"version() is not empty");

  const std::string good=data_path(dir,"tiny.ogv");
  const std::string out=data_path(tmp,"api_test_out.ogv");
  long noise=0;
  rehuff_theora::Status st=run(good,out,rehuff_theora::Options{},&noise);
  check(st==rehuff_theora::Status::ok,"recompress succeeds on tiny.ogv");
  check(noise==0,"default options write nothing to stderr");
  check(file_size(out)>0,"recompress produced output");
  check(file_size(out)<file_size(good),"output is smaller than input");

  // a truncated file must come back as a status, not as exit()
  const std::string trunc=data_path(tmp,"api_test_trunc.ogv");
  {
    std::FILE *src=std::fopen(good.c_str(),"rb");
    std::FILE *dst=std::fopen(trunc.c_str(),"wb");
    if(src!=nullptr&&dst!=nullptr){
      char buf[900];
      size_t n=std::fread(buf,1,sizeof(buf),src);
      std::fwrite(buf,1,n,dst);
    }
    if(src!=nullptr)std::fclose(src);
    if(dst!=nullptr)std::fclose(dst);
  }
  const std::string truncout=data_path(tmp,"api_test_trunc_out.ogv");
  st=run(trunc,truncout,rehuff_theora::Options{},&noise);
  check(st==rehuff_theora::Status::headers_truncated,
   "truncated input returns headers_truncated");
  check(noise==0,"a failing call is silent too");

  std::printf("%d failure(s)\n",failures);
  return failures==0?0:1;
}
