#pragma once

#include "file_manager.h"

FileManagerResult file_manager_worker_list_start(const FileManagerProvider& provider, const char* path,
                                                 FileManagerSort sort, bool descending,
                                                 const char* cursor);
FileManagerResult file_manager_worker_storage_mutation_start(FileManagerStorageMutation operation,
                                                             const char* path, const char* provider_id = "storage");
FileManagerResult file_manager_worker_upload_reserve();
FileManagerResult file_manager_worker_upload_finish_start(FileManagerUpload* upload);
bool file_manager_worker_complete();
FileManagerResult file_manager_worker_result();
const FileManagerPage* file_manager_worker_page();
void file_manager_worker_release();
void file_manager_poll();
