static inline CGRect
tray_content_rect(CGSize cell, CGSize content, double scale)
{
	double s = scale > 0 ? scale : 1;
	return CGRectMake(round((cell.width - content.width) * s / 2) / s,
	                  round((cell.height - content.height) * s / 2) / s,
	                  content.width, content.height);
}
