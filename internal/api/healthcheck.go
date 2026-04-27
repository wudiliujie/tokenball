package api

import (
	"context"
	"net/http"
	"time"
)

// HealthCheck performs a single GET against url and returns 0 on HTTP 200,
// 1 otherwise. Refactored out of main so a unit test can exercise both the
// success and failure paths without poking os.Exit.
func HealthCheck(url string, timeout time.Duration) int {
	if timeout <= 0 {
		timeout = 3 * time.Second
	}
	ctx, cancel := context.WithTimeout(context.Background(), timeout)
	defer cancel()
	req, err := http.NewRequestWithContext(ctx, http.MethodGet, url, nil)
	if err != nil {
		return 1
	}
	resp, err := http.DefaultClient.Do(req)
	if err != nil {
		return 1
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		return 1
	}
	return 0
}
