package main

import (
	"database/sql"
	"encoding/json"
	"errors"
	"fmt"
	"log"
	"os"
	"path/filepath"
	"time"

	_ "modernc.org/sqlite"
)

// Everything the server remembers but the saves: one SQLite file. The server works with what it has in memory and writes each
// change here before it answers.
type store struct{ db *sql.DB }

const schema = `
CREATE TABLE settings (name TEXT PRIMARY KEY, value TEXT NOT NULL) STRICT;
CREATE TABLE accounts (
	id TEXT PRIMARY KEY, name TEXT NOT NULL, steam TEXT UNIQUE, discord TEXT UNIQUE, discord_name TEXT NOT NULL,
	admin INTEGER NOT NULL, blocked INTEGER NOT NULL,
	creates TEXT NOT NULL,                             -- may make games: '', 'asked', 'yes', 'no'
	most_made INTEGER NOT NULL, most_running INTEGER NOT NULL, -- 0: as the server's settings say
	since INTEGER NOT NULL, seen INTEGER NOT NULL
) STRICT;
CREATE TABLE sessions (hash TEXT PRIMARY KEY, account TEXT NOT NULL REFERENCES accounts ON DELETE CASCADE, until INTEGER NOT NULL) STRICT;
CREATE TABLE games (
	id TEXT PRIMARY KEY, maker TEXT NOT NULL, settings TEXT NOT NULL, started INTEGER NOT NULL, seed INTEGER NOT NULL,
	salt BLOB, hash BLOB, made INTEGER NOT NULL
) STRICT;
CREATE TABLE seats (
	game TEXT NOT NULL REFERENCES games ON DELETE CASCADE, number INTEGER NOT NULL,
	owner TEXT NOT NULL, name TEXT NOT NULL, civ TEXT NOT NULL, leader TEXT NOT NULL, PRIMARY KEY (game, number)
) STRICT;
CREATE TABLE entered (game TEXT NOT NULL REFERENCES games ON DELETE CASCADE, account TEXT NOT NULL, PRIMARY KEY (game, account)) STRICT;
PRAGMA user_version = 1;`

const second = `ALTER TABLE games ADD COLUMN lists TEXT NOT NULL DEFAULT '{}'; ALTER TABLE games ADD COLUMN referee TEXT NOT NULL DEFAULT ''; PRAGMA user_version = 2;`

// Who is a game's referee, who has seen all of it as that, and the key its saves are locked with; and who has played in it. Tables of their own that
// belong to no other, with the version as it was: a server from before it leaves them alone, so either can go on with what the other has written.
const referees = `CREATE TABLE IF NOT EXISTS referees (game TEXT PRIMARY KEY, account TEXT NOT NULL, name TEXT NOT NULL, knew TEXT NOT NULL, lock BLOB) STRICT;
CREATE TABLE IF NOT EXISTS played (game TEXT NOT NULL, account TEXT NOT NULL, PRIMARY KEY (game, account)) STRICT;
CREATE TABLE IF NOT EXISTS substitutes (game TEXT NOT NULL, place INTEGER NOT NULL, account TEXT NOT NULL, name TEXT NOT NULL, PRIMARY KEY (game, place)) STRICT;`

// All of it, as the server has it in memory.
type contents struct {
	Discord  string // this server's application at Discord (empty: no sign-in with Discord)
	Options  options
	Accounts []*account
	Games    []*game
}

func openStore(file string) (*store, error) {
	made, err := os.OpenFile(file, os.O_CREATE|os.O_RDWR, 0o600) // (nobody else's to read)
	if err != nil {
		return nil, err
	}
	made.Close()
	db, err := sql.Open("sqlite", "file:"+filepath.ToSlash(file)+"?_pragma=foreign_keys(1)&_pragma=busy_timeout(5000)&_pragma=trusted_schema(0)&_pragma=synchronous(FULL)")
	if err != nil {
		return nil, err
	}
	db.SetMaxOpenConns(1)
	s := &store{db}
	version := 0
	if err = db.QueryRow("PRAGMA user_version").Scan(&version); err == nil {
		switch version {
		case 0:
			err = s.change(func(t *sql.Tx) error { _, err := t.Exec(schema + second); return err })
		case 1:
			err = s.change(func(t *sql.Tx) error { _, err := t.Exec(second); return err })
		case 2:
		default:
			err = fmt.Errorf("%s is a newer server's", file)
		}
	}
	if err == nil {
		_, err = db.Exec(referees)
	}
	if err != nil {
		db.Close()
		return nil, err
	}
	return s, nil
}

func (s *store) close() error { return s.db.Close() }

func (s *store) change(do func(*sql.Tx) error) error {
	t, err := s.db.Begin()
	if err != nil {
		return err
	}
	if err := do(t); err != nil {
		t.Rollback()
		return err
	}
	return t.Commit()
}

func orNull(text string) any {
	if text == "" {
		return nil
	}
	return text
}

func putAccount(t *sql.Tx, u *account) error {
	_, err := t.Exec(`INSERT INTO accounts VALUES (?,?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT (id) DO UPDATE SET name=excluded.name, steam=excluded.steam,
		discord=excluded.discord, discord_name=excluded.discord_name, admin=excluded.admin, blocked=excluded.blocked, creates=excluded.creates,
		most_made=excluded.most_made, most_running=excluded.most_running, seen=excluded.seen`,
		u.ID, u.Name, orNull(u.Steam), orNull(u.Discord), u.DiscordName, u.Admin, u.Blocked, u.Creates, u.MostMade, u.MostRunning, u.Since.Unix(), u.Seen.Unix())
	if err == nil {
		_, err = t.Exec("DELETE FROM sessions WHERE account=?", u.ID)
	}
	for hash, until := range u.Sessions {
		if err == nil {
			_, err = t.Exec("INSERT INTO sessions VALUES (?,?,?)", hash, u.ID, until.Unix())
		}
	}
	return err
}

func putGame(t *sql.Tx, g *game) error {
	about, _ := json.Marshal(g.Settings)
	from, _ := json.Marshal(g.Lists)
	_, err := t.Exec("DELETE FROM games WHERE id=?", g.ID)
	if err == nil {
		_, err = t.Exec("INSERT INTO games VALUES (?,?,?,?,?,?,?,?,?,?)", g.ID, g.Maker, string(about), g.Started, g.Seed, g.Salt, g.Hash, g.Made.Unix(), string(from), g.Referee)
	}
	if knew, _ := json.Marshal(g.Knew); err == nil && (g.Judge != "" || len(g.Knew) > 0 || g.Lock != nil) {
		_, err = t.Exec("INSERT OR REPLACE INTO referees VALUES (?,?,?,?,?)", g.ID, g.Judge, g.JudgeName, string(knew), g.Lock)
	} else if err == nil {
		_, err = t.Exec("DELETE FROM referees WHERE game=?", g.ID)
	}
	if err == nil {
		_, err = t.Exec("DELETE FROM substitutes WHERE game=?", g.ID)
	}
	for i, s := range g.Subs {
		if err == nil {
			_, err = t.Exec("INSERT INTO substitutes VALUES (?,?,?,?)", g.ID, i, s.Account, s.Name)
		}
	}
	if err == nil {
		_, err = t.Exec("DELETE FROM played WHERE game=?", g.ID)
	}
	for _, id := range g.Played {
		if err == nil {
			_, err = t.Exec("INSERT INTO played VALUES (?,?)", g.ID, id)
		}
	}
	for i, p := range g.Seats {
		if err == nil {
			_, err = t.Exec("INSERT INTO seats VALUES (?,?,?,?,?,?)", g.ID, i, p.Owner, p.Name, p.Civ, p.Leader)
		}
	}
	for _, id := range g.In {
		if err == nil {
			_, err = t.Exec("INSERT INTO entered VALUES (?,?)", g.ID, id)
		}
	}
	return err
}

func putSettings(t *sql.Tx, discord string, o options) error {
	b, _ := json.Marshal(o)
	_, err := t.Exec("INSERT OR REPLACE INTO settings VALUES ('discord', ?), ('options', ?)", discord, string(b))
	return err
}

func (s *store) account(u *account) error {
	return s.change(func(t *sql.Tx) error { return putAccount(t, u) })
}

func (s *store) game(g *game) error {
	return s.change(func(t *sql.Tx) error { return putGame(t, g) })
}

func (s *store) drop(id string) error {
	return s.change(func(t *sql.Tx) error {
		_, err := t.Exec("DELETE FROM games WHERE id=?", id)
		if err == nil {
			_, err = t.Exec("DELETE FROM referees WHERE game=?", id)
		}
		if err == nil {
			_, err = t.Exec("DELETE FROM played WHERE game=?", id)
		}
		if err == nil {
			_, err = t.Exec("DELETE FROM substitutes WHERE game=?", id)
		}
		return err
	})
}

func (s *store) forget(account string) error {
	_, err := s.db.Exec("DELETE FROM accounts WHERE id=?", account)
	return err
}

func (s *store) settings(discord string, o options) error {
	return s.change(func(t *sql.Tx) error { return putSettings(t, discord, o) })
}

// All of it at once, in place of what was there.
func (s *store) write(all contents) error {
	return s.change(func(t *sql.Tx) error {
		_, err := t.Exec("DELETE FROM games; DELETE FROM referees; DELETE FROM played; DELETE FROM substitutes; DELETE FROM accounts")
		for _, u := range all.Accounts {
			if err == nil {
				err = putAccount(t, u)
			}
		}
		for _, g := range all.Games {
			if err == nil {
				err = putGame(t, g)
			}
		}
		if err == nil {
			err = putSettings(t, all.Discord, all.Options)
		}
		return err
	})
}

func (s *store) rows(ask string, each func(scan func(...any) error) error) error {
	r, err := s.db.Query(ask)
	if err != nil {
		return err
	}
	defer r.Close()
	for r.Next() {
		if err := each(r.Scan); err != nil {
			return err
		}
	}
	return r.Err()
}

func (s *store) read() (contents, error) {
	all := contents{Options: usual}
	accounts, games := map[string]*account{}, map[string]*game{}
	return all, errors.Join(
		s.rows("SELECT name, value FROM settings", func(scan func(...any) error) error {
			var name, value string
			err := scan(&name, &value)
			if name == "discord" {
				all.Discord = value
			} else if name == "options" && err == nil {
				err = json.Unmarshal([]byte(value), &all.Options)
			}
			return err
		}),
		s.rows("SELECT id, name, ifnull(steam,''), ifnull(discord,''), discord_name, admin, blocked, creates, most_made, most_running, since, seen FROM accounts ORDER BY since, rowid",
			func(scan func(...any) error) error {
				u := &account{Sessions: map[string]time.Time{}}
				var since, seen int64
				err := scan(&u.ID, &u.Name, &u.Steam, &u.Discord, &u.DiscordName, &u.Admin, &u.Blocked, &u.Creates, &u.MostMade, &u.MostRunning, &since, &seen)
				u.Since, u.Seen = time.Unix(since, 0), time.Unix(seen, 0)
				all.Accounts = append(all.Accounts, u)
				accounts[u.ID] = u
				return err
			}),
		s.rows("SELECT hash, account, until FROM sessions", func(scan func(...any) error) error {
			var hash, id string
			var until int64
			err := scan(&hash, &id, &until)
			if u := accounts[id]; u != nil {
				u.Sessions[hash] = time.Unix(until, 0)
			}
			return err
		}),
		s.rows("SELECT id, maker, settings, started, seed, salt, hash, made, lists, referee FROM games ORDER BY made, id", func(scan func(...any) error) error {
			g := &game{}
			var about, from string
			var made int64
			err := scan(&g.ID, &g.Maker, &about, &g.Started, &g.Seed, &g.Salt, &g.Hash, &made, &from, &g.Referee)
			if err == nil {
				err = errors.Join(json.Unmarshal([]byte(about), &g.Settings), json.Unmarshal([]byte(from), &g.Lists))
			}
			g.Made = time.Unix(made, 0)
			all.Games = append(all.Games, g)
			games[g.ID] = g
			return err
		}),
		s.rows("SELECT game, owner, name, civ, leader FROM seats ORDER BY game, number", func(scan func(...any) error) error {
			var id string
			var p seat
			err := scan(&id, &p.Owner, &p.Name, &p.Civ, &p.Leader)
			if g := games[id]; g != nil {
				g.Seats = append(g.Seats, p)
			}
			return err
		}),
		s.rows("SELECT game, account FROM entered", func(scan func(...any) error) error {
			var id, who string
			err := scan(&id, &who)
			if g := games[id]; g != nil {
				g.In = append(g.In, who)
			}
			return err
		}),
		s.rows("SELECT game, account, name, knew, lock FROM referees", func(scan func(...any) error) error {
			var id, account, name, knew string
			var lock []byte
			err := scan(&id, &account, &name, &knew, &lock)
			if g := games[id]; g != nil && err == nil {
				g.Judge, g.JudgeName, g.Lock = account, name, lock
				err = json.Unmarshal([]byte(knew), &g.Knew)
			}
			return err
		}),
		s.rows("SELECT game, account, name FROM substitutes ORDER BY game, place", func(scan func(...any) error) error {
			var id, account, name string
			err := scan(&id, &account, &name)
			if g := games[id]; g != nil && err == nil {
				g.Subs = append(g.Subs, substitute{account, name})
			}
			return err
		}),
		s.rows("SELECT game, account FROM played ORDER BY rowid", func(scan func(...any) error) error {
			var id, who string
			err := scan(&id, &who)
			if g := games[id]; g != nil {
				g.Played = append(g.Played, who)
			}
			return err
		}),
	)
}

// The server's file. What earlier ones kept in accounts.json and games.json is taken over, once.
func openData(data string) (*store, contents, error) {
	s, err := openStore(filepath.Join(data, "server.db"))
	if err != nil {
		return nil, contents{}, err
	}
	all, err := s.read()
	if err != nil {
		s.close()
		return nil, all, err
	}
	var before struct {
		DiscordID string
		All       []*account
	}
	old := func(name string, into any) bool {
		b, err := os.ReadFile(filepath.Join(data, name))
		if err == nil {
			err = json.Unmarshal(b, into)
		}
		if err != nil && !errors.Is(err, os.ErrNotExist) {
			log.Printf("%s cannot be taken over: %v", name, err)
		}
		return err == nil
	}
	if len(all.Accounts) == 0 && old("accounts.json", &before) {
		all.Discord, all.Accounts = before.DiscordID, before.All
		old("games.json", &all.Games)
		for _, g := range all.Games {
			g.Made = time.Now()
			for _, u := range all.Accounts {
				if u.ID == g.Maker { // (who made games may go on doing so)
					u.Creates = "yes"
				}
			}
		}
		if err := s.write(all); err != nil {
			s.close()
			return nil, all, err
		}
		for _, name := range []string{"accounts.json", "games.json"} {
			os.Rename(filepath.Join(data, name), filepath.Join(data, name+".old"))
		}
		log.Printf("%d players and %d games taken over into server.db", len(all.Accounts), len(all.Games))
	}
	return s, all, nil
}
