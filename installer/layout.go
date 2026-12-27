package main

import (
	"archive/zip"
	"bytes"
	"fmt"
	"image"
	"image/draw"
	"image/png"
	"io/fs"
	"regexp"
	"strconv"
)

const wideLayoutWidth = 1260
const menuPictureHeight = 300

var (
	bounds    = regexp.MustCompile(`(<property id=")(9|10|20|21)(" value=")(-?[0-9]+)(")`)
	menuState = regexp.MustCompile(`(?s)<hmiState\b[^>]*\bid="64800"[^>]*>.*?</hmiState>`)
)

func (p panel) layoutWidth() int {
	return min(wideLayoutWidth, 540*p.width/p.height-180)
}

func fitSize(value, width int) int {
	if value < 0 {
		return -fitSize(-value, width)
	}
	return (value*width + wideLayoutWidth/2) / wideLayoutWidth
}

func fitXML(raw []byte, width int) []byte {
	fit := func(data []byte, menu bool) []byte {
		return bounds.ReplaceAllFunc(data, func(prop []byte) []byte {
			parts := bounds.FindSubmatch(prop)
			id := string(parts[2])
			before, _ := strconv.Atoi(string(parts[4]))
			after := fitSize(before, width)
			if id == "9" || id == "10" {
				after = max(1, after)
			}
			if menu && id == "21" { // keep the menu picture centered in its pane
				after = before + (menuPictureHeight-fitSize(menuPictureHeight, width))/2
			}
			return fmt.Appendf(nil, "%s%s%s%d%s", parts[1], parts[2], parts[3], after, parts[5])
		})
	}
	var out bytes.Buffer
	end := 0
	for _, state := range menuState.FindAllIndex(raw, -1) {
		out.Write(fit(raw[end:state[0]], false))
		out.Write(fit(raw[state[0]:state[1]], true))
		end = state[1]
	}
	out.Write(fit(raw[end:], false))
	return out.Bytes()
}

func fitImages(raw []byte, width int) ([]byte, error) {
	source, err := zip.NewReader(bytes.NewReader(raw), int64(len(raw)))
	if err != nil {
		return nil, err
	}
	var buf bytes.Buffer
	archive := zip.NewWriter(&buf)
	for _, file := range source.File {
		raw, err := fs.ReadFile(source, file.Name)
		if err != nil {
			return nil, err
		}
		bitmap, err := png.Decode(bytes.NewReader(raw))
		if err != nil {
			return nil, fmt.Errorf("%s: %w", file.Name, err)
		}
		size := bitmap.Bounds().Size()
		raster := resizeRGBA(bitmap, max(1, fitSize(size.X, width)), max(1, fitSize(size.Y, width)))
		writer, err := archive.Create(file.Name)
		if err != nil {
			return nil, err
		}
		if err := (&png.Encoder{CompressionLevel: png.BestSpeed}).Encode(writer, raster); err != nil {
			return nil, err
		}
	}
	if err := archive.Close(); err != nil {
		return nil, err
	}
	return buf.Bytes(), nil
}

// Interpolate premultiplied RGBA to preserve transparent edges.
func resizeRGBA(src image.Image, width, height int) *image.RGBA {
	size := src.Bounds().Size()
	input := image.NewRGBA(image.Rect(0, 0, size.X, size.Y))
	draw.Draw(input, input.Bounds(), src, src.Bounds().Min, draw.Src)
	output := image.NewRGBA(image.Rect(0, 0, width, height))
	for y := 0; y < height; y++ {
		posY := y * (size.Y - 1) * 256 / max(1, height-1)
		y0 := posY >> 8
		y1 := min(y0+1, size.Y-1)
		wy := posY & 255
		for x := 0; x < width; x++ {
			posX := x * (size.X - 1) * 256 / max(1, width-1)
			x0 := posX >> 8
			x1 := min(x0+1, size.X-1)
			wx := posX & 255
			for c := 0; c < 4; c++ {
				a := int(input.Pix[y0*input.Stride+x0*4+c])*(256-wx) + int(input.Pix[y0*input.Stride+x1*4+c])*wx
				b := int(input.Pix[y1*input.Stride+x0*4+c])*(256-wx) + int(input.Pix[y1*input.Stride+x1*4+c])*wx
				output.Pix[y*output.Stride+x*4+c] = byte((a*(256-wy) + b*wy + 32768) >> 16)
			}
		}
	}
	return output
}
