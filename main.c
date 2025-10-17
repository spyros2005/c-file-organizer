// main.c — File Organizer (friendlier double-click behavior)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
  #include <windows.h>
  #define PATH_SEP "\\"
#else
  #include <unistd.h>
  #include <dirent.h>
  #define PATH_SEP "/"
#endif

#define MAX_PATH_LEN 1024

typedef struct { const char* folder; const char* extensions[12]; } Category;

static Category categories[] = {
  {"Images",    {"jpg","jpeg","png","gif","bmp","webp","svg",NULL}},
  {"Documents", {"pdf","doc","docx","txt","xls","xlsx","ppt","pptx","csv","md",NULL}},
  {"Audio",     {"mp3","wav","flac","aac","m4a","ogg",NULL}},
  {"Videos",    {"mp4","mkv","mov","avi","wmv","webm",NULL}},
  {"Archives",  {"zip","rar","7z","tar","gz","bz2","xz",NULL}},
  {"Code",      {"c","h","cpp","hpp","py","java","js","ts","html","css",NULL}},
  {NULL,{NULL}}
};

static int ensure_dir(const char* path){
#ifdef _WIN32
  DWORD a = GetFileAttributesA(path);
  if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) return 0;
  if (CreateDirectoryA(path, NULL)) return 0;
  if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
  fprintf(stderr, "CreateDirectory failed: %s (err=%lu)\n", path, (unsigned long)GetLastError());
  return -1;
#else
  struct stat st;
  if (stat(path,&st)==0){ if(S_ISDIR(st.st_mode)) return 0; fprintf(stderr,"Not a dir: %s\n",path); return -1; }
  if (mkdir(path,0755)==0) return 0;
  perror("mkdir"); return -1;
#endif
}

static int is_regular_file(const char* path){
#ifdef _WIN32
  DWORD a = GetFileAttributesA(path);
  return (a!=INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY);
#else
  struct stat st; if(stat(path,&st)!=0) return 0; return S_ISREG(st.st_mode);
#endif
}

static const char* ext_of(const char* name){
  const char* dot = strrchr(name,'.'); return (!dot||dot==name)? "" : dot+1;
}

static int ieq(const char* a, const char* b){ // case-insensitive eq (ASCII)
  for(; *a||*b; ++a,++b){ char ca=*a, cb=*b;
    if(ca>='A'&&ca<='Z') ca+=32; if(cb>='A'&&cb<='Z') cb+=32;
    if(ca!=cb) return 0; }
  return 1;
}

static const char* category_for(const char* ext){
  if(!ext||!*ext) return "Other";
  for(int i=0; categories[i].folder; ++i){
    for(int j=0; categories[i].extensions[j]; ++j){
      if(ieq(ext,categories[i].extensions[j])) return categories[i].folder;
    }
  }
  return "Other";
}

static void join(char* out, size_t n, const char* a, const char* b){
  snprintf(out,n,"%s" PATH_SEP "%s",a,b);
}

static void move_file(const char* src, const char* dst){
#ifdef _WIN32
  MoveFileExA(src, dst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
#else
  rename(src,dst);
#endif
}

static void process_dir(const char* root, int dry_run){
#ifdef _WIN32
  char pattern[MAX_PATH_LEN]; snprintf(pattern,sizeof(pattern), "%s\\*.*", root);
  WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA(pattern,&fd);
  if(h==INVALID_HANDLE_VALUE){ fprintf(stderr,"Cannot open: %s\n",root); return; }
  do{
    if(strcmp(fd.cFileName,".")==0 || strcmp(fd.cFileName,"..")==0) continue;
    char src[MAX_PATH_LEN]; join(src,sizeof(src),root,fd.cFileName);
    if(!is_regular_file(src)) continue;
    const char* ext = ext_of(fd.cFileName);
    const char* cat = category_for(ext);
    char target_dir[MAX_PATH_LEN]; join(target_dir,sizeof(target_dir),root,cat);
    if(!dry_run && ensure_dir(target_dir)!=0) continue;
    char dst[MAX_PATH_LEN]; join(dst,sizeof(dst),target_dir,fd.cFileName);
    if(dry_run) printf("[DRY] %s -> %s\n", src, dst);
    else { move_file(src,dst); printf("[OK ] %s -> %s\n", src, dst); }
  } while(FindNextFileA(h,&fd));
  FindClose(h);
#else
  DIR* d = opendir(root); if(!d){ perror("opendir"); return; }
  struct dirent* de;
  while((de = readdir(d))){
    if(strcmp(de->d_name,".")==0 || strcmp(de->d_name,"..")==0) continue;
    char src[MAX_PATH_LEN]; join(src,sizeof(src),root,de->d_name);
    if(!is_regular_file(src)) continue;
    const char* ext = ext_of(de->d_name);
    const char* cat = category_for(ext);
    char target_dir[MAX_PATH_LEN]; join(target_dir,sizeof(target_dir),root,cat);
    if(!dry_run && ensure_dir(target_dir)!=0) continue;
    char dst[MAX_PATH_LEN]; join(dst,sizeof(dst),target_dir,de->d_name);
    if(dry_run) printf("[DRY] %s -> %s\n", src, dst);
    else { rename(src,dst); printf("[OK ] %s -> %s\n", src, dst); }
  }
  closedir(d);
#endif
}

int main(int argc, char* argv[]){
  const char* path = NULL;
  int dry_run = 0;
  int double_click = (argc == 1); // άνοιγμα χωρίς arguments

#ifdef _WIN32
  char cwd[MAX_PATH_LEN]; DWORD n = GetCurrentDirectoryA(sizeof(cwd), cwd);
  if(n==0 || n>=sizeof(cwd)) strncpy(cwd,".",sizeof(cwd)-1);
#else
  char cwd[MAX_PATH_LEN]; if(!getcwd(cwd,sizeof(cwd))) strncpy(cwd,".",sizeof(cwd)-1);
#endif

  // parsing
  for(int i=1;i<argc;i++){
    if(strcmp(argv[i],"-p")==0 && i+1<argc) path = argv[++i];
    else if(strcmp(argv[i],"-n")==0) dry_run = 1;
    else if(strcmp(argv[i],"-h")==0 || strcmp(argv[i],"--help")==0){
      printf("Usage: %s -p <folder> [-n]\n", argv[0]);
      return 0;
    }
  }
  if(!path){ path = cwd; } // default τρέχων φάκελος

  printf("Organizing: %s\n", path);
  printf("Mode: %s\n\n", dry_run? "dry-run (no changes)" : "apply");
  process_dir(path, dry_run);
  printf("\nDone.\n");

  if(double_click){
    printf("Press Enter to exit...");
    fflush(stdout);
    getchar(); // κρατά το παράθυρο ανοιχτό σε double-click
  }
  return 0;
}
