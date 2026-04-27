package api

import (
	"net/http"
	"net/http/httptest"
	"testing"
	"time"
)

func TestHealthCheck_OK(t *testing.T) {
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.WriteHeader(http.StatusOK)
	}))
	defer srv.Close()
	if got := HealthCheck(srv.URL+"/health", time.Second); got != 0 {
		t.Errorf("HealthCheck OK got %d, want 0", got)
	}
}

func TestHealthCheck_Non200(t *testing.T) {
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.WriteHeader(http.StatusServiceUnavailable)
	}))
	defer srv.Close()
	if got := HealthCheck(srv.URL+"/health", time.Second); got != 1 {
		t.Errorf("HealthCheck 503 got %d, want 1", got)
	}
}

func TestHealthCheck_Unreachable(t *testing.T) {
	// Bind+immediately close to grab a port nothing listens on.
	srv := httptest.NewServer(http.HandlerFunc(func(http.ResponseWriter, *http.Request) {}))
	url := srv.URL
	srv.Close()
	if got := HealthCheck(url+"/health", 500*time.Millisecond); got != 1 {
		t.Errorf("HealthCheck closed-port got %d, want 1", got)
	}
}
