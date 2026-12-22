#include "web_portal_utils.h"

#include "storage.h"
#if HAS_FILESYSTEM
#include <memory>
#include <string.h>

struct FileStreamContext {
		File file;
		~FileStreamContext() { if (file) file.close(); }
};

void sendFileThrottled(AsyncWebServerRequest *request,
                       const char *path,
                       const char *content_type,
                       bool attachment,
                       bool no_store) {
		if (!request) return;

		auto ctx = std::make_shared<FileStreamContext>();
		ctx->file = Storage.open(path, "r");
		if (!ctx->file) {
				request->send(404, "application/json",
				              "{\"success\":false,\"message\":\"File read error\"}");
				return;
		}

		const size_t file_size = ctx->file.size();

		AsyncWebServerResponse *response = request->beginResponse(content_type, file_size,
				[ctx](uint8_t *buffer, size_t max_len, size_t index) -> size_t {
						if (!ctx->file || !ctx->file.available()) return 0;

						const size_t to_read = (max_len < HTTP_STREAM_CHUNK_SIZE)
						                       ? max_len : HTTP_STREAM_CHUNK_SIZE;
						return ctx->file.read(buffer, to_read);
				}
		);
		if (!response) {
				request->send(503, "application/json",
				              "{\"success\":false,\"message\":\"Cannot stream file\"}");
				return;
		}
		response->addHeader("X-Content-Type-Options", "nosniff");
		if (no_store) response->addHeader("Cache-Control", "no-store");
		if (attachment) {
				char disposition[512];
				size_t used = strlcpy(disposition, "attachment; filename=\"", sizeof(disposition));
				const char *name = strrchr(path, '/');
				name = name ? name + 1 : path;
				for (const char *cursor = name; *cursor && used + 3 < sizeof(disposition); ++cursor) {
						if (*cursor == '"' || *cursor == '\\') disposition[used++] = '\\';
						disposition[used++] = *cursor;
				}
				if (used + 2 < sizeof(disposition)) {
						disposition[used++] = '"';
						disposition[used] = '\0';
						response->addHeader("Content-Disposition", disposition);
				}
		}
		request->send(response);
}
#else
void sendFileThrottled(AsyncWebServerRequest* request, const char*, const char*, bool, bool) {
    if (request) request->send(404, "application/json", "{\"error\":\"filesystem unavailable\"}");
}
#endif
