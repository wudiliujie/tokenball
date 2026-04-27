package scanner

import (
	"bufio"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"sync"
	"syscall"
	"time"
)

// rawMessage mirrors the subset of JSONL fields we care about.
type rawMessage struct {
	Type      string    `json:"type"`
	Timestamp time.Time `json:"timestamp"`
	RequestID string    `json:"requestId"`
	Message   struct {
		ID    string `json:"id"`
		Model string `json:"model"`
		Usage struct {
			Input         uint64 `json:"input_tokens"`
			Output        uint64 `json:"output_tokens"`
			CacheRead     uint64 `json:"cache_read_input_tokens"`
			CacheCreation uint64 `json:"cache_creation_input_tokens"`
		} `json:"usage"`
	} `json:"message"`
}

type Scanner struct {
	dataDir string
	logger  func(string, ...any)

	mu      sync.Mutex
	cursors map[string]FileCursor // key = absolute path

	// stats from the latest scan
	lastScanAt        time.Time
	lastScanDuration  time.Duration
	lastErrorCount    int
	lastRecordCount   int
	lastFileCount     int
}

func New(dataDir string, logger func(string, ...any)) *Scanner {
	return &Scanner{
		dataDir: dataDir,
		logger:  logger,
		cursors: make(map[string]FileCursor),
	}
}

// ResetCursors drops all cursor state — next Scan re-reads every file from
// the beginning. Used on cross-midnight to avoid missing records.
func (s *Scanner) ResetCursors() {
	s.mu.Lock()
	s.cursors = make(map[string]FileCursor)
	s.mu.Unlock()
}

type ScanStats struct {
	ScanAt     time.Time
	Duration   time.Duration
	FileCount  int
	RecordCnt  int
	ErrorCount int
}

// Scan walks data_dir and returns new records found since last scan.
// Callers then feed the records into the aggregator.
func (s *Scanner) Scan() ([]Record, ScanStats, error) {
	start := time.Now()
	stats := ScanStats{ScanAt: start}

	if _, err := os.Stat(s.dataDir); err != nil {
		if errors.Is(err, fs.ErrNotExist) {
			return nil, stats, nil
		}
		return nil, stats, fmt.Errorf("stat data_dir: %w", err)
	}

	var out []Record

	err := filepath.WalkDir(s.dataDir, func(path string, d fs.DirEntry, walkErr error) error {
		if walkErr != nil {
			s.log("walk error on %s: %v", path, walkErr)
			stats.ErrorCount++
			return nil
		}
		if d.IsDir() || filepath.Ext(path) != ".jsonl" {
			return nil
		}
		stats.FileCount++
		recs, errs := s.scanFile(path)
		stats.ErrorCount += errs
		out = append(out, recs...)
		return nil
	})
	if err != nil {
		return out, stats, err
	}

	stats.RecordCnt = len(out)
	stats.Duration = time.Since(start)

	s.mu.Lock()
	s.lastScanAt = start
	s.lastScanDuration = stats.Duration
	s.lastErrorCount = stats.ErrorCount
	s.lastRecordCount = stats.RecordCnt
	s.lastFileCount = stats.FileCount
	s.mu.Unlock()

	return out, stats, nil
}

func (s *Scanner) scanFile(path string) ([]Record, int) {
	st, err := os.Stat(path)
	if err != nil {
		s.log("stat %s: %v", path, err)
		return nil, 1
	}
	inode := inodeOf(st)

	s.mu.Lock()
	cur, had := s.cursors[path]
	s.mu.Unlock()

	// Inode changed (rotate / rewrite) → restart from 0.
	if had && cur.Inode != inode {
		cur = FileCursor{Path: path, Offset: 0, Inode: inode}
	}
	if !had {
		cur = FileCursor{Path: path, Offset: 0, Inode: inode}
	}

	size := st.Size()
	if cur.Offset > size {
		// File truncated — restart.
		cur.Offset = 0
	}
	if cur.Offset == size {
		s.mu.Lock()
		s.cursors[path] = cur
		s.mu.Unlock()
		return nil, 0
	}

	f, err := os.Open(path)
	if err != nil {
		s.log("open %s: %v", path, err)
		return nil, 1
	}
	defer f.Close()

	if _, err := f.Seek(cur.Offset, io.SeekStart); err != nil {
		s.log("seek %s @ %d: %v", path, cur.Offset, err)
		return nil, 1
	}

	br := bufio.NewReaderSize(f, 64*1024)
	var (
		records  []Record
		errCount int
		consumed int64
	)

	for {
		line, err := br.ReadBytes('\n')
		if len(line) > 0 {
			// Only advance offset on a complete line (terminated by '\n')
			// to avoid swallowing a partial tail that is still being written.
			if line[len(line)-1] == '\n' {
				consumed += int64(len(line))
				if rec, ok := parseLine(line); ok {
					records = append(records, rec)
				} else if ok := isSkippable(line); !ok {
					errCount++
				}
			}
		}
		if err != nil {
			if !errors.Is(err, io.EOF) {
				s.log("read %s: %v", path, err)
				errCount++
			}
			break
		}
	}

	cur.Offset += consumed
	s.mu.Lock()
	s.cursors[path] = cur
	s.mu.Unlock()

	return records, errCount
}

// isSkippable: a line that legitimately has no usage block (e.g. user messages,
// synthetic assistant placeholders from /clear) should not be counted as a
// parse error.
func isSkippable(line []byte) bool {
	var probe struct {
		Type    string `json:"type"`
		Message struct {
			Model string `json:"model"`
		} `json:"message"`
	}
	if err := json.Unmarshal(line, &probe); err != nil {
		return false
	}
	// Non-assistant rows (user messages, summaries) never carry usage.
	if probe.Type != "assistant" {
		return true
	}
	// Synthetic assistant rows (e.g. /clear marker) have model = "<synthetic>"
	// and no usage; ccusage skips these too.
	if probe.Message.Model == "<synthetic>" {
		return true
	}
	return false
}

func parseLine(line []byte) (Record, bool) {
	var m rawMessage
	if err := json.Unmarshal(line, &m); err != nil {
		return Record{}, false
	}
	if m.Type != "assistant" {
		return Record{}, false
	}
	if m.Message.Model == "" || m.Timestamp.IsZero() {
		return Record{}, false
	}
	// Synthetic rows from `/clear`, tool_use side-effects, etc. sometimes
	// carry model = "<synthetic>". ccusage filters these; we do too.
	if m.Message.Model == "<synthetic>" {
		return Record{}, false
	}
	return Record{
		Timestamp: m.Timestamp,
		Model:     m.Message.Model,
		Counts: TokenCounts{
			Input:         m.Message.Usage.Input,
			Output:        m.Message.Usage.Output,
			CacheRead:     m.Message.Usage.CacheRead,
			CacheCreation: m.Message.Usage.CacheCreation,
		},
		MessageID: m.Message.ID,
		RequestID: m.RequestID,
	}, true
}

func inodeOf(fi os.FileInfo) uint64 {
	if st, ok := fi.Sys().(*syscall.Stat_t); ok {
		return st.Ino
	}
	return 0
}

func (s *Scanner) log(f string, a ...any) {
	if s.logger != nil {
		s.logger(f, a...)
	}
}
