// SD 文件管理。WebServer 只有一个请求线程。网络传输期间不持有 SdGuard。
#pragma once
#include "sdpath75.h"
#include <esp_crc.h>
#include <new>

namespace card {
static uint32_t revision = 0;

static String stamp() {
  // 防止旧标签页在重启、重挂或另一台设备改动后误操作同名文件。
  return String(revision, HEX) + "-" + String(gGallery.revision.load(), HEX);
}

static bool fresh() {
  return web.hasHeader("X-SD-Revision") && web.header("X-SD-Revision") == stamp();
}

static void respond(int status) {
  if (status == 500 || status == 502 || status == 503) webCheckSd = true;
  if (status == 200) {
    ++revision;
    webDiskStats();
    JsonDocument doc;
    doc["stamp"] = stamp();
    sendJson(doc);
    return;
  }
  const char* message = "文件名或操作无效";
  switch (status) {
    case 403: message = "系统文件受保护"; break;
    case 404: message = "文件或目录已不存在"; break;
    case 409: message = "已存在同名文件或目录"; break;
    case 412: message = "目录已变化，请刷新后重试"; break;
    case 413: message = "文件过大"; break;
    case 422: message = "图库 BMP 需要 800 × 480 的 8 位或 24 位未压缩图片"; break;
    case 423: message = "文件被占用、只读或目录非空"; break;
    case 503: message = "SD 卡正忙或不可用，请稍后重试"; break;
    case 500: message = "SD 卡写入失败，未保存文件"; break;
    case 502: message = "文件回读校验失败，未保存文件"; break;
    case 507: message = "存储空间或内存不足"; break;
  }
  web.send(status, "text/plain; charset=utf-8", message);
}

static int result(FRESULT r) {
  switch (r) {
    case FR_OK: return 200;
    case FR_NO_PATH: case FR_NO_FILE: return 404;
    case FR_EXIST: return 409;
    case FR_INVALID_NAME: case FR_INVALID_PARAMETER: return 400;
    case FR_DENIED: case FR_LOCKED: case FR_WRITE_PROTECTED: return 423;
    default: return 503;
  }
}

static String join(const String& parent, const String& name) {
  return parent == "/" ? "/" + name : parent + "/" + name;
}
static String parentOf(const String& path) {
  const int slash = path.lastIndexOf('/');
  return slash > 0 ? path.substring(0, slash) : String("/");
}

static Access access(const String& path, uint8_t attr) {
  Access a = accessFor(path.c_str());
  if (attr & (AM_SYS | AM_HID)) return Access::Private;
  if (a == Access::Normal && (attr & AM_RDO)) return Access::ReadOnly;
  return a;
}

// 必须逐段核对真实长文件名，防止用 FAT 短名别名绕过配置或系统目录保护。
static bool incomplete(const String& path, BYTE attr) {
  return !(attr & (AM_DIR | AM_SYS | AM_HID | AM_RDO)) && uploadPart(path.c_str());
}

static int lookup(const String& path, FILINFO& info, bool writing = false, bool deleting = false) {
  if (!pathOK(path.c_str(), path.length())) return 400;
  if (path == "/") {
    info.fattrib = AM_DIR;
    return writing ? 403 : 200;
  }
  int start = 1;
  for (;;) {
    int end = path.indexOf('/', start);
    const String sub = end < 0 ? path : path.substring(0, end);
    const FRESULT r = f_stat(sub.c_str(), &info);
    if (r != FR_OK) return result(r);
    if (strcmp(info.fname, sub.c_str()+start)) return 403;
    if (deleting && end < 0 && incomplete(sub, info.fattrib)) return 200;
    Access a = access(sub, info.fattrib);
    if (a == Access::Private || (writing && end < 0 && a != Access::Normal)) return 403;
    if (end < 0) return 200;
    if (!(info.fattrib & AM_DIR)) return 404;
    start = end+1;
  }
}

static int checkDestination(const String& path, bool dir) {
  if (!pathOK(path.c_str(), path.length()) || path == "/") return 400;
  FILINFO info;
  int status = lookup(parentOf(path), info);
  if (status != 200) return status;
  if (!(info.fattrib & AM_DIR)) return 404;
  if (accessFor(path.c_str()) != Access::Normal) return 403;
  if (photo(path.c_str()) && (dir || !validBmpName(path.c_str()+5))) return 400;
  FRESULT r = f_stat(path.c_str(), &info);
  if (r != FR_NO_FILE) return r == FR_OK ? 409 : result(r);
  if (photo(path.c_str())) {
    // 与图库的只创建语义一致，保留中断替换留下的旧图。
    for (const char* suffix : {".bak", ".part"}) {
      r = f_stat((path + suffix).c_str(), &info);
      if (r != FR_NO_FILE) return r == FR_OK ? 409 : result(r);
    }
  }
  return 200;
}

static int listDir(JsonDocument& doc) {
  const String path = web.arg("path"), search = web.arg("q");
  const long start = web.arg("start").toInt();
  if (start < 0 || search.length() > MaxName || strlen(search.c_str()) != search.length()) return 400;
  SdGuard guard(1000);
  if (!guard.held || !sdOk) return 503;
  FILINFO item;
  int status = lookup(path, item);
  if (status != 200) return status;
  if (!(item.fattrib & AM_DIR)) return 404;
  FF_DIR dir;
  FRESULT r = f_opendir(&dir, path.c_str());
  if (r != FR_OK) return result(r);
  JsonArray entries = doc["items"].to<JsonArray>();
  unsigned count = 0;
  while ((r = f_readdir(&dir, &item)) == FR_OK && item.fname[0]) {
    if (!strcmp(item.fname, ".") || !strcmp(item.fname, "..") || !contains(item.fname, search.c_str())) continue;
    if (count++ < unsigned(start) || entries.size() >= PageSize) continue;
    const String child = join(path, item.fname);
    Access a = access(child, item.fattrib);
    if (!pathOK(child.c_str(), child.length())) a = Access::Private;
    JsonObject obj = entries.add<JsonObject>();
    obj["n"] = String(item.fname);
    obj["dir"] = bool(item.fattrib & AM_DIR);
    obj["s"] = uint64_t(item.fsize);
    if (incomplete(child, item.fattrib)) obj["lock"] = "partial";
    else if (a != Access::Normal) obj["lock"] = a == Access::Private ? "private" : "system";
  }
  if (f_closedir(&dir) != FR_OK || r != FR_OK) return 503;
  doc["path"] = path;
  doc["stamp"] = stamp();
  doc["n"] = count;
  doc["limit"] = PageSize;
  return 200;
}

static void listFiles() {
  JsonDocument doc;
  int status = listDir(doc);
  if (status == 200) sendJson(doc);
  else respond(status);
}

static void invalidate(const String& path) {
  if (!photo(path.c_str())) return;
  thCacheDrop(path.substring(5));
  gGallery.changed();
}

// 删除只用 FatFs 自带的非递归操作，非空目录会被拒绝。目标始终在同一目录。
static int change() {
  const String op = web.arg("op"), path = web.arg("path"), name = web.arg("name");
  if (op != "mkdir" && op != "rename" && op != "delete") return 400;
  if (op != "delete" && (!nameOK(name.c_str(), name.length()) || strlen(name.c_str()) != name.length())) return 400;
  SdGuard guard(2000);
  if (!guard.held || !sdOk) return 503;
  if (!fresh()) return 412;
  FILINFO item;
  int status = lookup(path, item, op != "mkdir", op == "delete");
  if (status != 200) return status;
  const bool folder = item.fattrib & AM_DIR;
  if (op == "mkdir") {
    if (!folder) return 400;
    const String dest = join(path, name);
    status = checkDestination(dest, true);
    return status == 200 ? result(f_mkdir(dest.c_str())) : status;
  }
  const bool managed = !folder && photo(path.c_str()) && validBmpName(path.c_str()+5);
  const bool rename = op == "rename";
  if (managed && (!webCommands || !uxQueueSpacesAvailable(webCommands))) return 503;
  if (rename) {
    const String dest = join(parentOf(path), name);
    status = checkDestination(dest, folder);
    if (status != 200) return status;
    if (photo(dest.c_str()) != managed) return 422;
    status = result(f_rename(path.c_str(), dest.c_str()));
    if (status == 200 && managed) thCacheDrop(name);
  } else status = result(f_unlink(path.c_str()));
  if (status == 200 && managed) {
    invalidate(path);
    WebCommand cmd{rename ? Action::Renamed : Action::Deleted};
    path.substring(5).toCharArray(cmd.text, sizeof(cmd.text));
    if (rename) name.toCharArray(cmd.extra, sizeof(cmd.extra));
    // 唯一的生产者是当前 WebServer 线程，操作前已经为命令确认过队列空间。
    xQueueSend(webCommands, &cmd, 0);
  }
  return status;
}

// 只为当前传输分配固定大小的缓冲及一个 FatFs 句柄。大文件不会占满内存。
constexpr size_t Chunk = 16384;
struct Stream {
  std::unique_ptr<FIL> file;
  std::unique_ptr<uint8_t[]> data;
  uint32_t mount = 0;
  bool opened = false;
  bool valid() const { return sdOk && mount == gSdMountId; }
  int open(const String& path, BYTE mode, size_t capacity = Chunk) {
    mount = gSdMountId;
    data.reset(new(std::nothrow) uint8_t[capacity]);
    file.reset(new(std::nothrow) FIL{});
    if (!file || !data) return 507;
    const FRESULT r = f_open(file.get(), path.c_str(), mode);
    opened = r == FR_OK;
    return result(r);
  }
  bool close() {
    if (!opened) return true;
    opened = false;
    if (!valid()) return false;
    const FRESULT r = f_close(file.get());
    if (r != FR_OK) Serial.printf("files: close error=%d\n", int(r));
    return r == FR_OK;
  }
  // 与相框共用每 4 KiB 最多三次的读卡策略。FatFs 出错后要重开，不能
  // 直接在已报错的句柄上重试，也不能把部分数据交给网络。
  bool readBlock(const String& path, size_t length, uint32_t offset, uint32_t count) {
    SdGuard guard(4500);
    if (!guard.held || !valid()) return false;
    const uint32_t start = millis();
    auto read = [&](uint32_t off, uint8_t* dst, uint32_t n, unsigned retry) {
      if (retry) {
        close();
        delay(12);
      }
      if (!opened) opened = f_open(file.get(), path.c_str(), FA_READ) == FR_OK;
      if (!opened || f_size(file.get()) != length) return false;
      if (f_tell(file.get()) != off && (f_lseek(file.get(), off) != FR_OK || f_tell(file.get()) != off))
        return false;
      // 首次批量读，重试改用单扇区，避开同一条连续传输命令反复报错。
      for (UINT pos = 0; pos < n; ) {
        const UINT part = retry && n-pos > 512 ? 512 : n-pos;
        UINT got = 0;
        const FRESULT r = f_read(file.get(), dst+pos, part, &got);
        if (r != FR_OK || got != part) {
          Serial.printf("files: read error=%d at=%u got=%u retry=%u\n", int(r), unsigned(off+pos), got, retry);
          return false;
        }
        pos += got;
      }
      return true;
    };
    return bmpReadSpan(offset, data.get(), count, read, [&]() { return millis() - start >= 9000U; });
  }
  ~Stream() {
    if (opened) {
      SdGuard guard;
      if (guard.held) close();
    }
  }
};

static String attachment(const String& path) {
  const char* hex = "0123456789ABCDEF";
  String value = "attachment; filename*=UTF-8''";
  for (size_t i = path.lastIndexOf('/')+1; i < path.length(); ++i) {
    uint8_t c = path[i];
    if (isalnum(c) || c == '-' || c == '_' || c == '.') value += char(c);
    else { value += '%'; value += hex[c>>4]; value += hex[c&15]; }
  }
  return value;
}

static void download() {
  // 分批预读，避免每次 TCP 发包后立刻读下一段。读卡期间不发送网络数据。
  constexpr size_t Batch = 4 * Chunk;
  const String path = web.arg("path");
  Stream in;
  FILINFO info;
  SdGuard lock(2000);
  int status = !lock.held || !sdOk ? 503 : !fresh() ? 412 : lookup(path, info);
  if (status == 200 && (info.fattrib & AM_DIR)) status = 400;
  size_t batch = Batch;
  if (status == 200) {
    if (info.fsize <= Chunk) batch = Chunk;
    status = in.open(path, FA_READ, batch);
    if (status == 507 && batch > Chunk) {
      batch = Chunk;
      status = in.open(path, FA_READ);
    }
  }
  lock.release();
  if (status != 200) { respond(status); return; }
  size_t left = info.fsize;
  size_t ready = left < batch ? left : batch;
  if (ready && !in.readBlock(path, info.fsize, 0, ready)) { respond(503); return; }
  web.sendHeader("Content-Disposition", attachment(path));
  web.sendHeader("Cache-Control", "no-store");
  web.sendHeader("X-Content-Type-Options", "nosniff");
  web.setContentLength(left);
  web.send(200, "application/octet-stream", "");
  while (left) {
    if (web.client().write(in.data.get(), ready) != ready) {
      web.client().stop();
      return;
    }
    left -= ready;
    if (!left) break;
    delay(16);
    ready = left < batch ? left : batch;
    if (!in.readBlock(path, info.fsize, info.fsize-left, ready)) {
      // 已发送长度，截断连接让浏览器报错，绝不把错误描述拼入文件。
      webCheckSd = true;
      web.client().stop();
      return;
    }
  }
}

struct Upload : Stream {
  String dest, temp;
  static constexpr size_t VerifyChunk = 4096;
  std::unique_ptr<uint8_t[]> verify;
  size_t total = 0, received = 0, buffered = 0;
  uint32_t checksum = 0;
  bool owned = false;

  int begin() {
    dest = WebServer::urlDecode(web.header("X-Path"));
    total = web.clientContentLength();
    if (total > 0x7fffffffU || (photo(dest.c_str()) && total > UP_CAP)) return 413;
    SdGuard guard(2000);
    if (!guard.held || !sdOk) return 503;
    if (!fresh()) return 412;
    const int check = checkDestination(dest, false);
    if (check != 200) return check;
    uint64_t capacity, used;
    if (!sdReadSpace(capacity, used)) return 503;
    if (total > capacity-used) return 507;
    temp = "/.epd-upload-" + String(esp_random(), HEX) + ".part";
    const int status = open(temp, FA_READ | FA_WRITE | FA_CREATE_NEW);
    owned = status == 200;
    return status;
  }

  int flush() {
    if (!buffered) return 200;
    // 只对会进入相框轮播的 BMP 做格式校验。原始文件内容不做转换。
    if (received == buffered && photo(dest.c_str()) &&
        !bmpParse(data.get(), total, IMG_W, IMG_H, true).ok) return 422;
    if (!verify) verify.reset(new(std::nothrow) uint8_t[VerifyChunk]);
    if (!verify) return 507;
    checksum = esp_crc32_le(checksum, data.get(), buffered);
    // 让网络任务有机会收完本批数据和发送 ACK，在等待时释放卡给相框。
    delay(12);
    SdGuard guard(4500);
    if (!guard.held || !valid()) return 503;
    const size_t offset = received - buffered;
    // 不在已经出错的 FatFs 句柄上追加。完整保留当前块，重新定位后整块重写。
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
      if (attempt) {
        close(); // 设备忙后旧句柄可能已失效。不能再用它推断已写入的长度。
        delay(30U * attempt);
        if (!valid() || !fresh()) return 412;
        opened = f_open(file.get(), temp.c_str(), FA_READ | FA_WRITE | FA_OPEN_EXISTING) == FR_OK;
        if (!opened) continue;
        if (f_size(file.get()) < offset || f_size(file.get()) > total) return 500;
        if (f_lseek(file.get(), offset) != FR_OK) continue;
      }
      if (f_tell(file.get()) != offset) return 500;
      // 一次最多预留 1 MiB，先把簇链和目录项落盘。大文件按需继续扩展。
      const size_t end = offset + buffered;
      if (end > f_size(file.get())) {
        const size_t limit = offset + 1024U*1024U;
        const size_t target = total < limit ? total : limit;
        FRESULT r = f_lseek(file.get(), target);
        if (r == FR_OK && f_size(file.get()) != target) return 507;
        if (r == FR_OK) r = f_sync(file.get());
        if (r == FR_OK) r = f_lseek(file.get(), offset);
        if (r != FR_OK || f_tell(file.get()) != offset) {
          Serial.printf("files: allocate error=%d at=%u retry=%u\n", int(r), unsigned(offset), attempt);
          continue;
        }
      }
      // 批量传输出错时，重试改用单扇区。最后一块需要同步尾部不足扇区的数据。
      size_t pos = 0;
      FRESULT r = FR_OK;
      while (pos < buffered) {
        const UINT n = attempt && buffered-pos > 512 ? 512 : buffered-pos;
        UINT written = 0;
        r = f_write(file.get(), data.get()+pos, n, &written);
        if (r != FR_OK) break;
        if (written != n) return 507;
        pos += n;
      }
      if (r == FR_OK && end == total) r = f_sync(file.get());
      if (r != FR_OK || f_tell(file.get()) != end) {
        Serial.printf("files: write error=%d at=%u retry=%u\n", int(r), unsigned(offset+pos), attempt);
        continue;
      }
      // 源数据还在，在接收下一块前比对。块边界按扇区对齐，末块已同步。
      // 不能只根据 f_write 的返回值判断，卡重新就绪时也可能丢掉部分扇区。
      r = f_lseek(file.get(), offset);
      pos = 0;
      while (r == FR_OK && pos < buffered && f_tell(file.get()) == offset+pos) {
        const size_t limit = attempt ? 512 : VerifyChunk;
        const UINT n = buffered-pos > limit ? limit : buffered-pos;
        UINT got = 0;
        r = f_read(file.get(), verify.get(), n, &got);
        if (r != FR_OK || got != n || memcmp(verify.get(), data.get()+pos, n)) break;
        pos += n;
      }
      if (pos != buffered || f_tell(file.get()) != end) {
        Serial.printf("files: check error=%d at=%u retry=%u\n", int(r), unsigned(offset+pos), attempt);
        continue;
      }
      buffered = 0;
      return 200;
    }
    return 500;
  }

  int append(const uint8_t* src, size_t size) {
    if (size > total-received) return 400;
    while (size) {
      size_t n = size < Chunk-buffered ? size : Chunk-buffered;
      memcpy(data.get()+buffered, src, n);
      src += n; size -= n; buffered += n; received += n;
      if (buffered == Chunk) {
        int status = flush();
        if (status != 200) return status;
      }
    }
    return 200;
  }

  int commit() {
    if (received != total) return 400;
    if (!total && photo(dest.c_str())) return 422;
    int status = flush();
    if (status != 200) return status;
    verify.reset();
    {
      SdGuard guard(4500);
      if (!guard.held || !valid()) return 503;
      if (!close()) return 500;
    }
    // 先逐块核对落盘内容，网络和回读共用缓冲，各段之间给显示任务用卡。
    uint32_t actual = 0;
    for (size_t pos = 0; pos < total; ) {
      const size_t n = total - pos > Chunk ? Chunk : total - pos;
      if (!readBlock(temp, total, pos, n)) return 503;
      actual = esp_crc32_le(actual, data.get(), n);
      pos += n;
    }
    SdGuard guard(4500);
    if (!guard.held || !valid()) return 503;
    if (!fresh()) return 412;
    if (!close()) return 500;
    FILINFO info;
    if (checksum != actual || f_stat(temp.c_str(), &info) != FR_OK || info.fsize != total) {
      Serial.printf("files: verify failed bytes=%u crc_match=%d\n", unsigned(total), int(checksum == actual));
      return 502;
    }
    status = checkDestination(dest, false);
    if (status != 200) return status;
    status = result(f_rename(temp.c_str(), dest.c_str()));
    if (status == 200) {
      owned = false;
      invalidate(dest);
    }
    return status;
  }

  ~Upload() {
    if (!owned) return;
    SdGuard guard;
    if (!guard.held || !valid()) return;
    close();
    const FRESULT r = f_unlink(temp.c_str());
    if (r != FR_OK && r != FR_NO_FILE) Serial.printf("files: discard error=%d\n", int(r));
  }
};

static std::unique_ptr<Upload> upload;
static int uploadStatus = 400;
static void receive() {
  if (!web.hasRaw()) return;
  HTTPRaw& raw = web.raw();
  if (raw.status == RAW_START) {
    web.client().setTimeout(3000);
    upload.reset(new(std::nothrow) Upload);
    uploadStatus = upload ? upload->begin() : 507;
  } else if (raw.status == RAW_WRITE) {
    if (uploadStatus == 200 && upload) uploadStatus = upload->append(raw.buf, raw.currentSize);
  } else {
    if (raw.status == RAW_ABORTED) uploadStatus = 400;
    else if (raw.status == RAW_END && uploadStatus == 200 && upload) uploadStatus = upload->commit();
    upload.reset();
  }
}

static void routes() {
  revision = esp_random();
  web.on("/api/files", HTTP_GET, listFiles);
  web.on("/api/files/download", HTTP_GET, download);
  web.on("/api/files/change", HTTP_POST, []() { respond(change()); });
  web.on("/api/files/upload", HTTP_POST, []() {
    const int status = uploadStatus;
    uploadStatus = 400;
    respond(status);
  }, receive);
}
} // namespace card
