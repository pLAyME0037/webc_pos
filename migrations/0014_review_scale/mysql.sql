-- ============================================================================
-- 0014_review_scale -- MySQL/MariaDB port of the review/interaction scale
-- migration. ALTERs the existing tables in place (no trigger dependency),
-- counters are maintained by the C/TS writers on this dialect because the
-- repo keeps MySQL free of trigger bodies (the naive semicolon splitter).
-- ============================================================================

-- ---------------------------------------------------------------------------
-- 1. product_reviews: thread metadata, flags, counters, keyset indexes.
-- ---------------------------------------------------------------------------
ALTER TABLE product_reviews
    ADD COLUMN root_id VARCHAR(36) NULL,
    ADD COLUMN depth INT NOT NULL DEFAULT 0,
    ADD COLUMN flags INT NOT NULL DEFAULT 0,
    ADD COLUMN like_count INT NOT NULL DEFAULT 0,
    ADD COLUMN reply_count INT NOT NULL DEFAULT 0;

UPDATE product_reviews r
LEFT JOIN product_reviews p ON p.id = r.parent_id
SET r.root_id = CASE
        WHEN r.parent_id IS NULL THEN NULL
        WHEN p.parent_id IS NULL THEN p.id
        ELSE p.parent_id
    END,
    r.depth = CASE
        WHEN r.parent_id IS NULL THEN 0
        WHEN p.parent_id IS NULL THEN 1
        ELSE 2
    END;

ALTER TABLE product_reviews ADD CONSTRAINT chk_product_reviews_thread CHECK (
    (parent_id IS NULL AND root_id IS NULL AND depth = 0)
    OR (parent_id IS NOT NULL AND root_id IS NOT NULL
        AND depth >= 1 AND depth <= 5)
);

-- One live root review per user/product. The generated key is NULL on
-- replies and on soft-deleted roots, so those never collide.
ALTER TABLE product_reviews
    ADD COLUMN root_user_key VARCHAR(80)
        GENERATED ALWAYS AS (
            CASE WHEN parent_id IS NULL AND deleted_at IS NULL
                 THEN CONCAT(product_id, ':', user_id)
                 ELSE NULL END
        ) STORED;
CREATE UNIQUE INDEX uq_product_reviews_root_user
    ON product_reviews(root_user_key);

CREATE INDEX idx_product_reviews_product_feed
    ON product_reviews(product_id, deleted_at, created_at, id);
CREATE INDEX idx_product_reviews_parent_feed
    ON product_reviews(parent_id, deleted_at, created_at, id);
CREATE INDEX idx_product_reviews_user_feed
    ON product_reviews(user_id, deleted_at, created_at, id);
CREATE INDEX idx_product_reviews_rating
    ON product_reviews(product_id, rating, deleted_at);

UPDATE product_reviews SET like_count = 0, reply_count = 0;
UPDATE product_reviews r
JOIN (SELECT review_id, COUNT(*) c FROM review_likes GROUP BY review_id) x
    ON x.review_id = r.id
SET r.like_count = x.c;
UPDATE product_reviews r
JOIN (SELECT parent_id, COUNT(*) c FROM product_reviews
      WHERE parent_id IS NOT NULL AND deleted_at IS NULL
      GROUP BY parent_id) x
    ON x.parent_id = r.id
SET r.reply_count = x.c;

CREATE INDEX idx_review_likes_user ON review_likes(user_id, created_at);

-- ---------------------------------------------------------------------------
-- 2. Per-product counters + star histogram.
-- ---------------------------------------------------------------------------
ALTER TABLE products
    ADD COLUMN review_count INT NOT NULL DEFAULT 0,
    ADD COLUMN rating_count INT NOT NULL DEFAULT 0,
    ADD COLUMN rating_sum INT NOT NULL DEFAULT 0,
    ADD COLUMN comment_count INT NOT NULL DEFAULT 0;

CREATE TABLE IF NOT EXISTS product_review_stars (
    product_id VARCHAR(36) NOT NULL,
    rating INT NOT NULL CHECK (rating >= 1 AND rating <= 5),
    count INT NOT NULL DEFAULT 0,
    PRIMARY KEY (product_id, rating)
);

INSERT IGNORE INTO product_review_stars (product_id, rating, count)
SELECT product_id, rating, COUNT(*)
FROM product_reviews
WHERE parent_id IS NULL AND rating IS NOT NULL AND deleted_at IS NULL
GROUP BY product_id, rating;

UPDATE products p
LEFT JOIN (
    SELECT product_id,
           SUM(CASE WHEN parent_id IS NULL THEN 1 ELSE 0 END) AS review_count,
           SUM(CASE WHEN parent_id IS NULL AND rating IS NOT NULL
                    THEN 1 ELSE 0 END) AS rating_count,
           COALESCE(SUM(CASE WHEN parent_id IS NULL THEN rating ELSE 0 END), 0)
               AS rating_sum,
           COUNT(*) AS comment_count
    FROM product_reviews
    WHERE deleted_at IS NULL
    GROUP BY product_id
) s ON s.product_id = p.id
SET p.review_count = COALESCE(s.review_count, 0),
    p.rating_count = COALESCE(s.rating_count, 0),
    p.rating_sum = COALESCE(s.rating_sum, 0),
    p.comment_count = COALESCE(s.comment_count, 0);

-- ---------------------------------------------------------------------------
-- 3. Typed interaction kinds + flags + edge rows.
-- ---------------------------------------------------------------------------
CREATE TABLE IF NOT EXISTS interaction_kind_dicts (
    id INT PRIMARY KEY,
    label TEXT NOT NULL,
    sort_order INT NOT NULL DEFAULT 0
);

INSERT IGNORE INTO interaction_kind_dicts (id, label, sort_order) VALUES
    (0, 'Review',     0),
    (1, 'Like',       1),
    (2, 'Comment',    2),
    (3, 'Cart touch', 3),
    (4, 'View',       4),
    (5, 'Share',      5),
    (6, 'Purchase',   6),
    (7, 'Custom',     7);

ALTER TABLE customer_interactions
    ADD COLUMN kind INT NULL,
    ADD COLUMN flags INT NOT NULL DEFAULT 0;

UPDATE customer_interactions SET kind = CASE
    WHEN UPPER(COALESCE(interaction_type, '')) = 'REVIEW'     THEN 0
    WHEN UPPER(COALESCE(interaction_type, '')) = 'LIKE'       THEN 1
    WHEN UPPER(COALESCE(interaction_type, '')) = 'COMMENT'    THEN 2
    WHEN UPPER(COALESCE(interaction_type, '')) = 'CART_TOUCH' THEN 3
    WHEN UPPER(COALESCE(interaction_type, '')) = 'VIEW'       THEN 4
    WHEN UPPER(COALESCE(interaction_type, '')) = 'SHARE'      THEN 5
    WHEN UPPER(COALESCE(interaction_type, '')) = 'PURCHASE'   THEN 6
    ELSE 7
END;

ALTER TABLE customer_interactions
    MODIFY COLUMN kind INT NOT NULL DEFAULT 0;
ALTER TABLE customer_interactions DROP COLUMN interaction_type;

CREATE INDEX idx_customer_interactions_customer
    ON customer_interactions(customer_id, created_at, id);
CREATE INDEX idx_customer_interactions_user
    ON customer_interactions(user_id, created_at, id);
CREATE INDEX idx_customer_interactions_kind
    ON customer_interactions(kind, created_at, id);

CREATE TABLE IF NOT EXISTS customer_interaction_kinds (
    interaction_id VARCHAR(36) NOT NULL,
    kind INT NOT NULL,
    PRIMARY KEY (interaction_id, kind)
);

INSERT IGNORE INTO customer_interaction_kinds (interaction_id, kind)
SELECT id, kind FROM customer_interactions;
