-- SPDX-License-Identifier: AGPL-3.0-only
-- Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
-- Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
--
-- PoseStudio error-report tables (MySQL 5.7+ / MariaDB). See report.php, errors.php and README.md.
-- Run once:  mysql -u <user> -p <database> < schema.sql
--
-- Every DATETIME holds UTC (report.php and errors.php put their sessions on UTC).

-- One row per PROBLEM: the reports that share a fingerprint. What the developers work from.
CREATE TABLE IF NOT EXISTS error_groups (
  fingerprint    CHAR(16)      NOT NULL,   -- the client's hash: kind, category, the message without its numbers, the stack's top
  kind           VARCHAR(16)   NOT NULL,   -- crash / error / failure / slow / unclean
  category       VARCHAR(64)   NOT NULL,   -- import.fbx, render.cycles, crash.exception, hang.import.figure ...
  message        VARCHAR(600)  NOT NULL,   -- as first reported
  first_seen     DATETIME      NOT NULL,
  last_seen      DATETIME      NOT NULL,
  first_version  VARCHAR(16)   NOT NULL,
  last_version   VARCHAR(16)   NOT NULL,
  reports        INT UNSIGNED  NOT NULL DEFAULT 0,  -- every report ever filed under it
  installs       INT UNSIGNED  NOT NULL DEFAULT 0,  -- distinct installs that sent one
  status         VARCHAR(8)    NOT NULL DEFAULT 'open',  -- open / fixed / ignored
  fixed_in       VARCHAR(16)   NOT NULL DEFAULT '',      -- the version the fix is in (a report from it or later reopens the group)
  regressed      TINYINT       NOT NULL DEFAULT 0,       -- reopened by such a report
  note           TEXT          NULL,                     -- the developers' own
  PRIMARY KEY (fingerprint),
  KEY idx_status_seen (status, last_seen),
  KEY idx_kind        (kind, last_seen)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- The reports themselves, whole (the JSON as sent, scrubbed again on arrival). A group keeps its
-- newest 50; all are deleted after 180 days (report.php).
CREATE TABLE IF NOT EXISTS error_reports (
  id           BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
  fingerprint  CHAR(16)        NOT NULL,
  received_at  DATETIME        NOT NULL,
  event_at     DATETIME        NULL,       -- when it happened, by the client's clock
  install_id   CHAR(36)        NOT NULL,   -- the install ping's random id: a copy of PoseStudio, not a person
  version      VARCHAR(16)     NOT NULL,
  kind         VARCHAR(16)     NOT NULL,
  os           VARCHAR(96)     NOT NULL DEFAULT '',
  gpu          VARCHAR(96)     NOT NULL DEFAULT '',
  ip_hash      CHAR(64)        NOT NULL,   -- daily-rotating keyed hash, never a raw address
  payload      MEDIUMTEXT      NOT NULL,   -- the report (JSON)
  PRIMARY KEY (id),
  KEY idx_group    (fingerprint, id),
  KEY idx_install  (install_id, received_at),
  KEY idx_ip       (ip_hash, received_at),
  KEY idx_received (received_at),
  KEY idx_version  (version, received_at)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Which installs have met which problem: the "installs" count of a group, and what a request to
-- delete one install's data removes.
CREATE TABLE IF NOT EXISTS error_group_installs (
  fingerprint  CHAR(16)      NOT NULL,
  install_id   CHAR(36)      NOT NULL,
  first_seen   DATETIME      NOT NULL,
  last_seen    DATETIME      NOT NULL,
  reports      INT UNSIGNED  NOT NULL DEFAULT 1,
  PRIMARY KEY (fingerprint, install_id),
  KEY idx_install (install_id),
  KEY idx_seen    (last_seen)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- Every request that was NOT filed, and why (no body is kept). Pruned after 30 days.
CREATE TABLE IF NOT EXISTS error_rejects (
  id           BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
  received_at  DATETIME        NOT NULL,
  reason       VARCHAR(32)     NOT NULL,
  method       VARCHAR(8)      NOT NULL,
  ip_hash      CHAR(64)        NOT NULL,
  PRIMARY KEY (id),
  KEY idx_received (received_at),
  KEY idx_reason   (reason, received_at)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;
