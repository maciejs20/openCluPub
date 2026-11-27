// Fixture catalogue of the fault_catalog_doc self-test: two groups listed in reverse file order.
inline constexpr notify::CatalogEntry kSys0[] = {
  { "sys.one", Severity::Warning, "Pierwszy", "subsystem", true, true },
  { "sys.two", Severity::Critical, "Drugi", "device", false, true },
};
inline constexpr notify::CatalogEntry kNet0[] = {
  { "net.three", Severity::Error, "Trzeci", "channel", true, false },
};
inline constexpr Group kGroups[] = {
  { Need::Ethernet, kNet0, std::size(kNet0) },
  { Need::Always, kSys0, std::size(kSys0) },
};
