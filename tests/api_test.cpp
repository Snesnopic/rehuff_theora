// checks the library contract that main.cpp is not allowed to paper over:
// silence by default, no exit(), caller keeps ownership of the streams.

#include "rehuff_theora.hpp"

#include <cstdio>
#include <cstring>
#include <string>
#include <exception>
#include <vector>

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
  // freopen hands back stderr itself, so there is nothing here to close
  if(std::freopen(errfile.c_str(),"w+",stderr)==nullptr){
    *_stderr_bytes=-1;
  }
  rehuff_theora::Status st=rehuff_theora::recompress(in,out,_opts);
  std::fflush(stderr);
  *_stderr_bytes=std::ftell(stderr);
  // the streams must still be usable, the library does not own them
  if(std::fseek(in,0,SEEK_SET)!=0||std::ferror(out)){
    std::printf("recompress left the caller's streams unusable\n");
    failures++;
  }
  std::fclose(in);
  std::fclose(out);
  return st;
}

// counts the distinct ogg logical streams in a file, by serial number
int stream_count(const std::string &_path){
  std::FILE *f=std::fopen(_path.c_str(),"rb");
  if(f==nullptr)return -1;
  std::vector<unsigned long> seen;
  int c=0;
  unsigned char win[4]={0,0,0,0};
  long pos=0;
  int ch;
  while((ch=std::fgetc(f))!=EOF){
    win[0]=win[1];win[1]=win[2];win[2]=win[3];win[3]=static_cast<unsigned char>(ch);
    pos++;
    if(win[0]=='O'&&win[1]=='g'&&win[2]=='g'&&win[3]=='S'){
      unsigned char hdr[24];
      if(std::fread(hdr,1,sizeof(hdr),f)!=sizeof(hdr))break;
      unsigned long serial=static_cast<unsigned long>(hdr[10])|static_cast<unsigned long>(hdr[11])<<8
       |static_cast<unsigned long>(hdr[12])<<16|static_cast<unsigned long>(hdr[13])<<24;
      bool known=false;
      for(unsigned long i : seen)if(i==serial)known=true;
      if(!known){seen.push_back(serial);c++;}
      std::fseek(f,pos+4,SEEK_SET);
    }
  }
  std::fclose(f);
  return c;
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

static int run_checks(int _argc,char **_argv){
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

  // a multiplexed file must come out with every logical stream it went in with
  const std::string skel=data_path(dir,"skel.ogv");
  const std::string skelout=data_path(tmp,"api_test_skel.ogv");
  if(file_size(skel)>0){
    st=run(skel,skelout,rehuff_theora::Options{},&noise);
    check(st==rehuff_theora::Status::ok,"recompress succeeds on skel.ogv");
    check(stream_count(skelout)==stream_count(skel),
     "every logical stream survives the rewrite");
    check(file_size(skelout)<file_size(skel),"multiplexed output is smaller");
  }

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

int main(int _argc,char **_argv){
  // std::string can throw, and main must not
  try{
    return run_checks(_argc,_argv);
  }
  catch(const std::exception &e){
    std::printf("unexpected exception: %s\n",e.what());
    return 1;
  }
}
