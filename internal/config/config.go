package config

import (
	"fmt"
	"os"
	"strconv"

	"gopkg.in/yaml.v3"
)

type Config struct {
	DataDir         string `yaml:"data_dir"`
	ListenAddr      string `yaml:"listen_addr"`
	ScanIntervalSec int    `yaml:"scan_interval_sec"`
	PricingPath     string `yaml:"pricing_path"`
	LogLevel        string `yaml:"log_level"`
	Timezone        string `yaml:"timezone"`
	// AuthToken: when non-empty, /api/* requires X-TokenBall-Auth header.
	// Leave empty to keep auth disabled (default).
	AuthToken string `yaml:"auth_token"`
	// ColdStartDays: keep aggregated buckets for the last N days (incl. today)
	// at startup and on rollover. 0 disables history (today only).
	ColdStartDays int `yaml:"cold_start_days"`
}

func Default() Config {
	home, _ := os.UserHomeDir()
	return Config{
		DataDir:         home + "/.claude/projects",
		ListenAddr:      "0.0.0.0:8787",
		ScanIntervalSec: 60,
		PricingPath:     "config/pricing.yaml",
		LogLevel:        "info",
		Timezone:        "Asia/Shanghai",
		AuthToken:       "",
		ColdStartDays:   7,
	}
}

func Load(path string) (Config, error) {
	c := Default()
	if path != "" {
		data, err := os.ReadFile(path)
		if err != nil {
			return c, fmt.Errorf("read config: %w", err)
		}
		if err := yaml.Unmarshal(data, &c); err != nil {
			return c, fmt.Errorf("parse config: %w", err)
		}
	}
	applyEnv(&c)
	if c.ScanIntervalSec <= 0 {
		return c, fmt.Errorf("scan_interval_sec must be > 0")
	}
	if c.DataDir == "" {
		return c, fmt.Errorf("data_dir required")
	}
	if c.PricingPath == "" {
		return c, fmt.Errorf("pricing_path required")
	}
	return c, nil
}

func applyEnv(c *Config) {
	if v := os.Getenv("TOKENBALL_DATA_DIR"); v != "" {
		c.DataDir = v
	}
	if v := os.Getenv("TOKENBALL_LISTEN_ADDR"); v != "" {
		c.ListenAddr = v
	}
	if v := os.Getenv("TOKENBALL_SCAN_INTERVAL_SEC"); v != "" {
		if n, err := strconv.Atoi(v); err == nil && n > 0 {
			c.ScanIntervalSec = n
		}
	}
	if v := os.Getenv("TOKENBALL_PRICING_PATH"); v != "" {
		c.PricingPath = v
	}
	if v := os.Getenv("TOKENBALL_LOG_LEVEL"); v != "" {
		c.LogLevel = v
	}
	if v := os.Getenv("TOKENBALL_TZ"); v != "" {
		c.Timezone = v
	}
	if v := os.Getenv("TOKENBALL_AUTH_TOKEN"); v != "" {
		c.AuthToken = v
	}
	if v := os.Getenv("TOKENBALL_COLD_START_DAYS"); v != "" {
		if n, err := strconv.Atoi(v); err == nil && n >= 0 {
			c.ColdStartDays = n
		}
	}
}
