// 品种表 · JSON 配置加载
// 职责：从 %APPDATA%\cyber-aquarium\species.json 读取品种定义，覆盖内置默认值。
// 首次启动若文件不存在，自动生成一份模板（含 4 个默认品种）。
// 不引入第三方 JSON 库——这里只需要解析「对象数组」这一种结构。
#include "aq.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// ---------------------------------------------------------------- 轻量 JSON 值
struct JsonVal {
  enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
  double num = 0;
  std::string str;
  std::vector<JsonVal> arr;
  std::vector<std::pair<std::string, JsonVal>> obj;

  const JsonVal* find(const char* key) const {
    if (type != Obj) return nullptr;
    for (const auto& kv : obj) if (kv.first == key) return &kv.second;
    return nullptr;
  }
};

// ---------------------------------------------------------------- 极简解析器（只够读品种表）
static const char* skipWs(const char* p) {
  while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') ++p;
  return p;
}

static bool parseValue(const char** pp, JsonVal& out);

static bool parseString(const char** pp, std::string& out) {
  const char* p = *pp;
  if (*p != '"') return false;
  ++p;
  out.clear();
  while (*p && *p != '"') {
    if (*p == '\\' && *(p + 1)) {
      char esc = *(p + 1);
      if (esc == 'n') out += '\n';
      else if (esc == 't') out += '\t';
      else if (esc == '"') out += '"';
      else if (esc == '\\') out += '\\';
      else if (esc == 'u' && *(p + 2) && *(p + 3) && *(p + 4) && *(p + 5)) {
        // \uXXXX → UTF-8（只处理 BMP 基本多文种平面，足够鱼类符号）
        unsigned code = 0;
        for (int i = 2; i < 6; ++i) {
          char c = *(p + i);
          code <<= 4;
          if (c >= '0' && c <= '9') code += c - '0';
          else if (c >= 'a' && c <= 'f') code += c - 'a' + 10;
          else if (c >= 'A' && c <= 'F') code += c - 'A' + 10;
        }
        if (code < 0x80) out += (char)code;
        else if (code < 0x800) { out += (char)(0xC0 | (code >> 6)); out += (char)(0x80 | (code & 0x3F)); }
        else { out += (char)(0xE0 | (code >> 12)); out += (char)(0x80 | ((code >> 6) & 0x3F)); out += (char)(0x80 | (code & 0x3F)); }
        p += 5;
      }
      p += 2;
    } else {
      out += *p++;
    }
  }
  if (*p != '"') return false;
  *pp = p + 1;
  return true;
}

static bool parseObject(const char** pp, JsonVal& out) {
  const char* p = skipWs(*pp);
  if (*p != '{') return false;
  ++p;
  out.type = JsonVal::Obj;
  p = skipWs(p);
  if (*p == '}') { *pp = p + 1; return true; }
  while (*p) {
    std::string key;
    if (!parseString(&p, key)) return false;
    p = skipWs(p);
    if (*p != ':') return false;
    ++p;
    JsonVal val;
    if (!parseValue(&p, val)) return false;
    out.obj.push_back({key, val});
    p = skipWs(p);
    if (*p == ',') { ++p; p = skipWs(p); continue; }
    if (*p == '}') { *pp = p + 1; return true; }
    return false;
  }
  return false;
}

static bool parseArray(const char** pp, JsonVal& out) {
  const char* p = skipWs(*pp);
  if (*p != '[') {
    FILE* dbg = fopen("debug-species.txt", "a");
    if (dbg) { fprintf(dbg, "parseArray: expected [ but got '%c' at pos\n", *p); fclose(dbg); }
    return false;
  }
  ++p;
  out.type = JsonVal::Arr;
  p = skipWs(p);
  if (*p == ']') { *pp = p + 1; return true; }
  while (*p) {
    JsonVal val;
    if (!parseValue(&p, val)) return false;
    out.arr.push_back(val);
    p = skipWs(p);
    if (*p == ',') { ++p; p = skipWs(p); continue; }
    if (*p == ']') { *pp = p + 1; return true; }
    return false;
  }
  return false;
}

static bool parseValue(const char** pp, JsonVal& out) {
  const char* p = skipWs(*pp);
  {
    FILE* dbg = fopen("debug-species.txt", "a");
    if (dbg) { fprintf(dbg, "parseValue: first char='%c' (0x%02X)\n", *p, (unsigned char)*p); fclose(dbg); }
  }
  if (*p == '{') { bool ok = parseObject(&p, out); *pp = p; return ok; }
  if (*p == '[') { bool ok = parseArray(&p, out); *pp = p; return ok; }
  if (*p == '"') { out.type = JsonVal::Str; bool ok = parseString(&p, out.str); *pp = p; return ok; }
  if (!strncmp(p, "true", 4)) { out.type = JsonVal::Bool; out.num = 1; p += 4; *pp = p; return true; }
  if (!strncmp(p, "false", 5)) { out.type = JsonVal::Bool; out.num = 0; p += 5; *pp = p; return true; }
  if (!strncmp(p, "null", 4)) { out.type = JsonVal::Null; p += 4; *pp = p; return true; }
  // 数字
  char* end = nullptr;
  double v = strtod(p, &end);
  if (end == p) return false;
  out.type = JsonVal::Num;
  out.num = v;
  *pp = end;
  return true;
}

// ---------------------------------------------------------------- UTF-8 → char32_t
static void utf8ToBody(const std::string& s, char32_t* out, int& len, int maxLen) {
  len = 0;
  size_t i = 0;
  while (i < s.size() && len < maxLen) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x80) { out[len++] = c; i += 1; }
    else if ((c >> 5) == 0x6 && i + 1 < s.size()) {
      out[len++] = ((c & 0x1F) << 6) | ((unsigned char)s[i + 1] & 0x3F);
      i += 2;
    } else if ((c >> 4) == 0xE && i + 2 < s.size()) {
      out[len++] = ((c & 0x0F) << 12) | (((unsigned char)s[i + 1] & 0x3F) << 6) | ((unsigned char)s[i + 2] & 0x3F);
      i += 3;
    } else { i += 1; }
  }
}

// ---------------------------------------------------------------- 文件路径
static std::wstring speciesPath() {
  const wchar_t* appdata = _wgetenv(L"APPDATA");
  std::wstring dir = appdata ? appdata : L".";
  dir += L"\\cyber-aquarium";
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir + L"\\species.json";
}

// 首次启动生成模板
static void writeDefaultTemplate() {
  FILE* f = _wfopen(speciesPath().c_str(), L"wb");
  if (!f) return;
  fputs("[\n", f);
  fputs("  {\n", f);
  fputs("    \"name\": \"clown\",\n", f);
  fputs("    \"base\": 2.4,\n", f);
  fputs("    \"greed\": 1.25,\n", f);
  fputs("    \"color\": \"#ff5a00\",\n", f);
  fputs("    \"body\": \"<\\u00B7)))><\",\n", f);
  fputs("    \"bodyOrder\": \"head\",\n", f);
  fputs("    \"bodyLen\": 7,\n", f);
  fputs("    \"temper\": 3,\n", f);
  fputs("    \"sleepWeight\": 1.2,\n", f);
  fputs("    \"petDwell\": 0.45,\n", f);
  fputs("    \"petHeartGap\": 0.62\n", f);
  fputs("  },\n", f);
  fputs("  {\n", f);
  fputs("    \"name\": \"shy\",\n", f);
  fputs("    \"base\": 2.6,\n", f);
  fputs("    \"greed\": 0.80,\n", f);
  fputs("    \"color\": \"#6ef9ff\",\n", f);
  fputs("    \"body\": \"<><\",\n", f);
  fputs("    \"bodyOrder\": \"head\",\n", f);
  fputs("    \"bodyLen\": 3,\n", f);
  fputs("    \"temper\": 0,\n", f);
  fputs("    \"sleepWeight\": 0.8,\n", f);
  fputs("    \"petDwell\": 0.85,\n", f);
  fputs("    \"petHeartGap\": 0.95\n", f);
  fputs("  },\n", f);
  fputs("  {\n", f);
  fputs("    \"name\": \"still\",\n", f);
  fputs("    \"base\": 2.2,\n", f);
  fputs("    \"greed\": 1.00,\n", f);
  fputs("    \"color\": \"#ff8ada\",\n", f);
  fputs("    \"body\": \"<\\u00B0><\",\n", f);
  fputs("    \"bodyOrder\": \"head\",\n", f);
  fputs("    \"bodyLen\": 4,\n", f);
  fputs("    \"temper\": 1,\n", f);
  fputs("    \"sleepWeight\": 1.8,\n", f);
  fputs("    \"petDwell\": 0.60,\n", f);
  fputs("    \"petHeartGap\": 0.78\n", f);
  fputs("  },\n", f);
  fputs("  {\n", f);
  fputs("    \"name\": \"calm\",\n", f);
  fputs("    \"base\": 1.9,\n", f);
  fputs("    \"greed\": 0.95,\n", f);
  fputs("    \"color\": \"#ffe28a\",\n", f);
  fputs("    \"body\": \"<\\u00B7)))><\",\n", f);
  fputs("    \"bodyOrder\": \"head\",\n", f);
  fputs("    \"bodyLen\": 7,\n", f);
  fputs("    \"temper\": 2,\n", f);
  fputs("    \"sleepWeight\": 2.2,\n", f);
  fputs("    \"petDwell\": 0.55,\n", f);
  fputs("    \"petHeartGap\": 0.85\n", f);
  fputs("  }\n", f);
  fputs("]\n", f);
  fclose(f);
}

// #rrggbb → u32
static u32 parseColor(const std::string& s) {
  if (s.size() >= 7 && s[0] == '#') {
    return (u32)strtoul(s.c_str() + 1, nullptr, 16);
  }
  return 0xff5a00;
}

// ---------------------------------------------------------------- 公开接口
// 从 JSON 加载品种表。返回品种数；失败时返回 0（调用方用内置默认值）。
// key 字符串用静态存储（动态扩容，避免指向临时缓冲区）
static std::vector<std::string> g_keys;

int loadSpeciesFromJson() {
  FILE* dbg = fopen("debug-species.txt", "w");
  if (dbg) {
    std::wstring p = speciesPath();
    char path[260];
    wcstombs(path, p.c_str(), 260);
    fprintf(dbg, "loadSpeciesFromJson called, path=%s\n", path);
    fclose(dbg);
  }
  FILE* f = _wfopen(speciesPath().c_str(), L"rb");
  if (!f) {
    FILE* dbg2 = fopen("debug-species.txt", "a");
    if (dbg2) {
      fprintf(dbg2, "_wfopen failed, errno=%d\n", errno);
      fclose(dbg2);
    }
    writeDefaultTemplate();
    return 0; // 首次：用内置默认
  }
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (sz <= 0 || sz > 65536) { fclose(f); return 0; }
  std::string buf(sz, '\0');
  fread(&buf[0], 1, sz, f);
  fclose(f);

  {
    FILE* dbg3 = fopen("debug-species.txt", "a");
    if (dbg3) {
      fprintf(dbg3, "file size=%ld, first 80 chars: %.80s\n", sz, buf.c_str());
      fclose(dbg3);
    }
  }

  JsonVal root;
  const char* p = buf.c_str();
  if (!parseValue(&p, root) || root.type != JsonVal::Arr) {
    FILE* dbg4 = fopen("debug-species.txt", "a");
    if (dbg4) {
      fprintf(dbg4, "JSON parse failed! root.type=%d, remaining at pos %ld\n", root.type, (long)(p - buf.c_str()));
      fclose(dbg4);
    }
    return 0;
  }

  SPECIES.clear(); // JSON 解析成功时，用 JSON 数据替换内置默认
  g_keys.clear();
  int count = 0;
  {
    FILE* dbg = fopen("debug-species.txt", "w");
    if (dbg) {
      fprintf(dbg, "JSON loaded %zu items\n", root.arr.size());
      fclose(dbg);
    }
  }
  for (const JsonVal& item : root.arr) {
    if (item.type != JsonVal::Obj) continue;
    const JsonVal* nameV = item.find("name");
    const JsonVal* baseV = item.find("base");
    const JsonVal* greedV = item.find("greed");
    const JsonVal* colorV = item.find("color");
    const JsonVal* bodyV = item.find("body");
    const JsonVal* orderV = item.find("bodyOrder");
    const JsonVal* lenV = item.find("bodyLen");
    const JsonVal* temperV = item.find("temper");
    const JsonVal* sleepWV = item.find("sleepWeight");
    const JsonVal* petDwellV = item.find("petDwell");
    const JsonVal* petGapV = item.find("petHeartGap");
    if (!nameV || !baseV || !bodyV) continue;

    // 写入全局品种表（动态 vector，不限条数）
    g_keys.push_back(nameV->str);
    SpeciesDef sp;
    sp.key = g_keys.back().c_str();
    sp.base = (float)baseV->num;
    sp.greed = greedV ? (float)greedV->num : 1.0f;
    sp.color = colorV ? parseColor(colorV->str) : 0xff5a00;
    int bodyLen = lenV ? (int)lenV->num : 0;
    utf8ToBody(bodyV->str, sp.body, sp.bodyLen, 12);
    // body 统一按「头 → 尾」存。老格式没有 bodyOrder 字段，是按「尾 → 头」写的，
    // 这里反转一次即可保持原有观感；新模板会写 "bodyOrder": "head"。
    if (!(orderV && orderV->str == "head")) std::reverse(sp.body, sp.body + sp.bodyLen);
    if (bodyLen > 0) sp.bodyLen = bodyLen;
    // 性格参数（可选，默认按索引取内置值）
    sp.temper = temperV ? (int)temperV->num : (count % 4);
    sp.sleepWeight = sleepWV ? sleepWV->num : 1.2;
    sp.petDwell = petDwellV ? petDwellV->num : 0.6;
    sp.petHeartGap = petGapV ? petGapV->num : 0.8;
    SPECIES.push_back(sp);
    count++;
    {
      FILE* dbg = fopen("debug-species.txt", "a");
      if (dbg) {
        fprintf(dbg, "loaded[%d]: name=%s temper=%d bodyLen=%d\n", count - 1, sp.key, sp.temper, sp.bodyLen);
        fclose(dbg);
      }
    }
  }
  return count;
}
