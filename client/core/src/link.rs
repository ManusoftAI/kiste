//! The connection to a server in one piece, as `kiste connect` prints it: `http://server:10041#token`. Also as `kiste phone` does:
//! `http://server:10041/phone#token`, or as its page copies it: `http://server:10041 token`.
use serde::{Deserialize, Serialize};

#[derive(Clone, PartialEq, Serialize, Deserialize)]
pub struct Link {
    pub url: String,
    pub token: String,
}

impl Link {
    pub fn parse(text: &str) -> Option<Link> {
        let text = text.trim();
        let (url, token) = text.split_once('#').or_else(|| text.split_once(char::is_whitespace))?;
        let (scheme, rest) = url.trim().split_once("://")?;
        let host = rest.split('/').next()?;
        let token = token.trim();
        let fine = matches!(scheme, "http" | "https") && !host.is_empty() && !host.contains(char::is_whitespace);
        if !fine || token.is_empty() || !token.chars().all(|c| c.is_ascii_graphic()) {
            return None;
        }
        Some(Link { url: format!("{scheme}://{host}"), token: token.into() })
    }
}

/// The token must not get into a log by accident.
impl std::fmt::Debug for Link {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        write!(f, "Link({})", self.url)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn all_forms() {
        let want = Some(Link { url: "http://10.0.0.5:10041".into(), token: "abc_1-2".into() });
        assert_eq!(Link::parse("http://10.0.0.5:10041#abc_1-2"), want);
        assert_eq!(Link::parse("http://10.0.0.5:10041/phone#abc_1-2"), want);
        assert_eq!(Link::parse("  http://10.0.0.5:10041 abc_1-2\n"), want);
    }

    #[test]
    fn not_a_connection() {
        for text in ["", "abc", "http://10.0.0.5:10041", "http://10.0.0.5#", "ftp://a#b", "http:// #b", "http://a b c"] {
            assert_eq!(Link::parse(text), None, "{text}");
        }
    }

    #[test]
    fn token_stays_out_of_logs() {
        assert!(!format!("{:?}", Link::parse("http://a#secret")).contains("secret"));
    }
}
