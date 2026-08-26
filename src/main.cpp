/********************************************************************
 *                                                                  *
 * THIS FILE IS PART OF THE OggTheora SOFTWARE CODEC SOURCE CODE.   *
 * USE, DISTRIBUTION AND REPRODUCTION OF THIS LIBRARY SOURCE IS     *
 * GOVERNED BY A BSD-STYLE SOURCE LICENSE INCLUDED WITH THIS SOURCE *
 * IN 'COPYING'. PLEASE READ THESE TERMS BEFORE DISTRIBUTING.       *
 *                                                                  *
 * THE Theora SOURCE CODE IS COPYRIGHT (C) 2002-2006                *
 * by the Xiph.Org Foundation http://www.xiph.org/                  *
 *                                                                  *
 ********************************************************************

  function: command line front end for rehuff_theora.

 ********************************************************************/

#include <cstdio>
#include <cstdlib>
#include <cstring>
#if defined(_WIN32)
# include <io.h>
# include <fcntl.h>
#endif
#include "rehuff_theora.hpp"

namespace{

const char *program_name="rehuff_theora";

void usage(){
  std::fprintf(stderr,"Usage: %s [-s <statsout.txt> ] "
   "<infile.ogv> <outfile.ogv>\n",program_name);
  std::exit(-1);
}

/*A stream plus whether we are the ones who opened it. stdin and stdout belong
   to whoever started us, and closing them is not ours to do.*/
struct Stream{
  std::FILE *f=nullptr;
  bool       owned=false;
};

Stream open_or_die(const char *_path,const char *_mode,std::FILE *_dash,
 const char *_what){
  Stream s;
  if(!std::strcmp(_path,"-")){
    s.f=_dash;
    return s;
  }
  s.f=std::fopen(_path,_mode);
  if(s.f==nullptr){
    std::fprintf(stderr,"Unable to open %s file '%s'.\n",_what,_path);
    std::exit(1);
  }
  s.owned=true;
  return s;
}

// upstream used getopt_long, which msvc has no header for. the accepted
// arguments are unchanged.
const char *option_value(int _argc,char **_argv,int &_i,const char *_what){
  if(_i+1>=_argc){
    std::fprintf(stderr,"Missing %s file after '%s'.\n",_what,_argv[_i]);
    std::exit(1);
  }
  return _argv[++_i];
}

}

int main(int _argc,char **_argv){
  Stream infile;
  Stream outfile;
  Stream statsfile;
  rehuff_theora::Options opts;
  // the cli keeps upstream's habit of reporting progress and dumping the
  // tables it computed, both on stderr
  opts.log_out=stderr;
  opts.dump_tables=true;
#if defined(_WIN32)
  /*We need to set stdin/stdout to binary mode on windows.*/
  /*Beware the evil #ifdef.
    We avoid these where we can, but this one we cannot.
    Don't add any more, you'll probably go to hell if you do.*/
  _setmode(_fileno(stdin),_O_BINARY);
  _setmode(_fileno(stdout),_O_BINARY);
#endif
  if(_argv[0]!=nullptr&&_argv[0][0]!='\0')program_name=_argv[0];
  // answered before anything is opened, so asking for the version cannot
  // truncate a file named on the same command line
  for(int i=1;i<_argc;i++){
    if(!std::strcmp(_argv[i],"--version")){
      std::printf("%s %s\n",program_name,rehuff_theora::version());
      return 0;
    }
  }
  for(int i=1;i<_argc;i++){
    const char *arg=_argv[i];
    if(!std::strcmp(arg,"-o")||!std::strcmp(arg,"--output")){
      outfile=open_or_die(option_value(_argc,_argv,i,"output"),"wb",stdout,
       "output");
    }
    else if(!std::strcmp(arg,"-s")||!std::strcmp(arg,"--output-stats")){
      statsfile=open_or_die(option_value(_argc,_argv,i,"statistics output"),
       "ab",stdout,"statistics output");
    }
    // an unknown flag and a third positional are different mistakes with the
    // same answer
    // NOLINTBEGIN(bugprone-branch-clone)
    else if(arg[0]=='-'&&arg[1]!='\0')usage();
    else if(infile.f==nullptr)infile=open_or_die(arg,"rb",stdin,"input");
    else if(outfile.f==nullptr)outfile=open_or_die(arg,"wb",stdout,"output");
    else usage();
    // NOLINTEND(bugprone-branch-clone)
  }
  if(infile.f==nullptr&&outfile.f==nullptr)usage();
  if(infile.f==nullptr)infile.f=stdin;
  if(outfile.f==nullptr)outfile.f=stdout;
  opts.stats_out=statsfile.f;
  rehuff_theora::Status st=rehuff_theora::recompress(infile.f,outfile.f,opts);
  if(outfile.owned)std::fclose(outfile.f);
  else std::fflush(outfile.f);
  if(infile.owned)std::fclose(infile.f);
  if(statsfile.owned)std::fclose(statsfile.f);
  else if(statsfile.f!=nullptr)std::fflush(statsfile.f);
  // upstream exited 1 for every one of these, keep that
  return st==rehuff_theora::Status::ok?0:1;
}
