/**
 * HTTP stuff
 */

void HTTP_Init (void);
void HTTP_Shutdown (void);
qboolean HTTP_QueueDownload (tdm_download_t *d);
void HTTP_ResolveOTDMServer (void);
void HTTP_ResolveStatsServer (void);
qboolean HTTP_PostJSON (const char *url, const char *token, char *json,
        size_t len);
void HTTP_WaitForRequests (int secs);
